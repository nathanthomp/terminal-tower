#include "include/game.h"
#include "include/protocol.h"
#include "include/queue.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define HEARTBEAT_INTERVAL 5
#define HEARTBEAT_TIMEOUT 15
#define RECONNECT_TIMEOUT_SECONDS 30

/**
 * Dispatching
 *
 * The first implementation of broadcast versus unicast message dispatching is to use a same length
 * array with type address. If the message at i is unicast, the target at [i] is the source. If the
 * target at [i] is broadcast, the target at [i] is null or zero initialized.
 *
 * The second potential implementation, and most likely the better implementation, is to flatten out
 * broadcast messages into a list of messages each wth a different address based on who that
 * broadcast needs to go to.
 */

/**
 * Multithreading
 *
 * The first implementation of client session multithreading is to have a single thread for each
 * client session with the main loop running on its own thread routing messages to the appropriate
 * client session thread through a message queue.
 *
 * The main thread handles session management, while session threads handle established-player
 * activity.
 */
typedef struct timespec Time;

typedef enum { DELIVERY_UNICAST, DELIVERY_BROADCAST } Delivery;

typedef struct {
    Message message;
    Delivery delivery;
    Address target;
} DeliverableMessage;

typedef struct {
    uint16_t id;
    bool active;
    bool awaiting_reconnect;
    bool thread_started;
    bool queue_initialized;
    Time last_activity;
    Time last_ping;
    Time reconnect_deadline;

    Address address;

    Game *game;
    pthread_mutex_t *game_mutex;
    Player player;

    pthread_t handler;
    pthread_mutex_t mutex;

    int socket;
    Protocol *protocol;

    Message incoming_queue_elements[QUEUE_CAPACITY];
    Queue incoming_queue;

    Queue *outgoing_queue;
} Session;

typedef struct {
    bool running;

    Game game;
    Protocol protocol;
    pthread_mutex_t game_mutex;
    Session sessions[MAX_PLAYERS];

    int socket;

    DeliverableMessage outgoing_queue_elements[QUEUE_CAPACITY];
    Queue outgoing_queue;
} Server;

Session *server_get_session(Server *server, const Address *address) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        Session *session = &server->sessions[i];
        pthread_mutex_lock(&session->mutex);
        bool matches = session->active &&
                       session->address.sin_addr.s_addr == address->sin_addr.s_addr &&
                       session->address.sin_port == address->sin_port;
        pthread_mutex_unlock(&session->mutex);
        if (matches) {
            return &server->sessions[i];
        }
    }
    return NULL;
}

bool server_session_active(Session *session) {
    pthread_mutex_lock(&session->mutex);
    bool active = session->active;
    pthread_mutex_unlock(&session->mutex);
    return active;
}

static void server_queue_game_state(Session *session, const bool reliable) {
    Game game;
    pthread_mutex_lock(session->game_mutex);
    game = *session->game;
    pthread_mutex_unlock(session->game_mutex);

    char buffer[MAX_MESSAGE_SIZE] = {0};
    game_serialize(&game, buffer);

    Message message = {0};
    message.type = MESSAGE_GAME_STATE;
    message.length = (uint16_t)(2 + game.player_count * 34);
    if (reliable) {
        message.flags |= MESSAGE_FLAG_RELIABLE;
    }
    memcpy(message.content, buffer, sizeof(message.content));
    DeliverableMessage deliverable = {
        .message = message,
        .delivery = DELIVERY_BROADCAST,
    };
    queue_enqueue(session->outgoing_queue, &deliverable);
}

void *server_session_handler(void *arg) {
    Session *session = arg;

    printf("[INFO] Player %s (%s:%d) connected to session %d\n", session->player.id,
           inet_ntoa(session->address.sin_addr), ntohs(session->address.sin_port), session->id);

    while (server_session_active(session)) {
        /**
         * Process all messages (network)
         */
        while (true) {
            Message message;
            if (!queue_dequeue(&session->incoming_queue, &message)) {
                break;
            }

            switch (message.type) {
            case MESSAGE_GAME_START: {
                bool changed = false;
                pthread_mutex_lock(session->game_mutex);
                if (session->game->state == STATE_READY) {
                    session->game->state = STATE_PLAYING;
                    changed = true;
                    printf("[INFO] Player %s (%s:%d) has started the game\n", session->player.id,
                           inet_ntoa(session->address.sin_addr), ntohs(session->address.sin_port));
                } else if (session->game->state == STATE_ENDED) {
                    game_reset(session->game);
                    if (session->game->player_count == MAX_PLAYERS) {
                        session->game->state = STATE_READY;
                    }
                    changed = true;
                }
                pthread_mutex_unlock(session->game_mutex);
                if (changed) {
                    server_queue_game_state(session, true);
                }
                break;
            }
            case MESSAGE_GAME_PAUSE: {
                printf("[INFO] Player %s (%s:%d) has paused the game: %.*s\n", session->player.id,
                       inet_ntoa(session->address.sin_addr), ntohs(session->address.sin_port),
                       (int)sizeof(message.content), message.content);
                break;
            }
            case MESSAGE_PLAYER_MOVE: {
                int delta_x = 0;
                if (memcmp(message.content, "left", sizeof("left")) == 0) {
                    delta_x = -1;
                } else if (memcmp(message.content, "right", sizeof("right")) == 0) {
                    delta_x = 1;
                }

                if (delta_x != 0) {
                    bool moved;
                    pthread_mutex_lock(session->game_mutex);
                    moved = game_move_player(session->game, session->player.id, delta_x, 0);
                    pthread_mutex_unlock(session->game_mutex);
                    if (moved) {
                        server_queue_game_state(session, false);
                    }
                }
                break;
            }
            case MESSAGE_PLAYER_JUMP: {
                pthread_mutex_lock(session->game_mutex);
                game_jump_player(session->game, session->player.id);
                pthread_mutex_unlock(session->game_mutex);
                break;
            }
            default:
                break;
            }
        }

        /**
         * Ping after 5 seconds without activity and disconnect after 15 seconds.
         */
        Time now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        pthread_mutex_lock(&session->mutex);
        Time last_activity = session->last_activity;
        Time last_ping = session->last_ping;
        pthread_mutex_unlock(&session->mutex);
        double elapsed =
            (now.tv_sec - last_activity.tv_sec) + (now.tv_nsec - last_activity.tv_nsec) / 1e9;
        double ping_elapsed =
            (now.tv_sec - last_ping.tv_sec) + (now.tv_nsec - last_ping.tv_nsec) / 1e9;

        if (elapsed >= HEARTBEAT_TIMEOUT) {
            pthread_mutex_lock(&session->mutex);
            session->active = false;
            pthread_mutex_unlock(&session->mutex);
        } else if (elapsed >= HEARTBEAT_INTERVAL && ping_elapsed >= HEARTBEAT_INTERVAL) {
            Message ping = message_init(MESSAGE_PING, "Ping");
            protocol_send(session->protocol, &ping, &session->address);
            pthread_mutex_lock(&session->mutex);
            clock_gettime(CLOCK_MONOTONIC, &session->last_ping);
            pthread_mutex_unlock(&session->mutex);
        }
    }

    DeliverableMessage disconnect = {
        .message = message_init(MESSAGE_PLAYER_DISCONNECTED, session->player.id),
        .delivery = DELIVERY_BROADCAST};
    disconnect.message.flags |= MESSAGE_FLAG_RELIABLE;
    queue_enqueue(session->outgoing_queue, &disconnect);

    bool pause_for_reconnect = false;
    bool send_game_state = false;
    pthread_mutex_lock(session->game_mutex);
    switch (session->game->state) {
    case STATE_PLAYING:
        session->game->state = STATE_PAUSED;
        pause_for_reconnect = true;
        send_game_state = true;
        printf("[INFO] Game paused due to player %s (%s:%d) disconnecting from session %d\n",
               session->player.id, inet_ntoa(session->address.sin_addr),
               ntohs(session->address.sin_port), session->id);
        break;
    case STATE_READY:
        session->game->state = STATE_WAITING;
        game_remove_player(session->game, &session->player);
        send_game_state = true;
        break;
    case STATE_WAITING:
    case STATE_PAUSED:
    case STATE_ENDED:
        game_remove_player(session->game, &session->player);
        send_game_state = true;
        break;
    }
    if (pause_for_reconnect) {
        Time now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        now.tv_sec += RECONNECT_TIMEOUT_SECONDS;
        pthread_mutex_lock(&session->mutex);
        session->awaiting_reconnect = true;
        session->reconnect_deadline = now;
        pthread_mutex_unlock(&session->mutex);
    }
    pthread_mutex_unlock(session->game_mutex);

    if (send_game_state) {
        server_queue_game_state(session, true);
    }

    printf("[INFO] Player %s (%s:%d) disconnected from session %d\n", session->player.id,
           inet_ntoa(session->address.sin_addr), ntohs(session->address.sin_port), session->id);

    return NULL;
}

static void server_session_join(Session *session) {
    pthread_mutex_lock(&session->mutex);
    bool thread_started = session->thread_started;
    pthread_t handler = session->handler;
    pthread_mutex_unlock(&session->mutex);

    if (thread_started) {
        pthread_join(handler, NULL);
        pthread_mutex_lock(&session->mutex);
        session->thread_started = false;
        pthread_mutex_unlock(&session->mutex);
    }
}

int server_session_connect(Session *session, const Player *player, const Address *address,
                           const int socket, Protocol *protocol, Queue *outgoing_queue, Game *game,
                           pthread_mutex_t *game_mutex) {
    server_session_join(session);

    pthread_mutex_lock(&session->mutex);
    bool queue_initialized = session->queue_initialized;
    session->active = false;
    session->queue_initialized = false;
    pthread_mutex_unlock(&session->mutex);
    if (queue_initialized) {
        queue_destroy(&session->incoming_queue);
    }
    queue_init(&session->incoming_queue, session->incoming_queue_elements, sizeof(Message));

    uint16_t session_id = 0;
    do {
        if (getrandom(&session_id, sizeof(session_id), 0) != sizeof(session_id)) {
            fprintf(stderr, "[ERROR] Failed to generate session id for player %s\n", player->id);
            queue_destroy(&session->incoming_queue);
            return -1;
        }
    } while (session_id == 0);

    pthread_mutex_lock(&session->mutex);
    session->id = session_id;
    session->address = *address;
    session->player = *player;
    session->game = game;
    session->game_mutex = game_mutex;
    session->socket = socket;
    session->protocol = protocol;
    session->outgoing_queue = outgoing_queue;
    session->queue_initialized = true;
    clock_gettime(CLOCK_MONOTONIC, &session->last_activity);
    session->last_ping = session->last_activity;
    session->active = true;
    pthread_mutex_unlock(&session->mutex);

    if (pthread_create(&session->handler, NULL, server_session_handler, session) != 0) {
        fprintf(stderr, "[ERROR] Failed to create session thread for player %s\n", player->id);
        pthread_mutex_lock(&session->mutex);
        session->active = false;
        pthread_mutex_unlock(&session->mutex);
        return -1;
    }

    pthread_mutex_lock(&session->mutex);
    session->thread_started = true;
    session->awaiting_reconnect = false;
    pthread_mutex_unlock(&session->mutex);
    return 0;
}

void server_session_process(Session *session, const Message *message) {
    pthread_mutex_lock(&session->mutex);
    if (session->active) {
        queue_enqueue(&session->incoming_queue, message);
        clock_gettime(CLOCK_MONOTONIC, &session->last_activity);
    }
    pthread_mutex_unlock(&session->mutex);
}

void server_session_disconnect(Session *session) {
    pthread_mutex_lock(&session->mutex);
    session->active = false;
    pthread_mutex_unlock(&session->mutex);
    server_session_join(session);
}

/**
 *
 */

void server_unicast(Server *server, const Address *address, Message *message) {
    protocol_send(&server->protocol, message, address);
}

void server_broadcast(Server *server, Message *message) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        Session *session = &server->sessions[i];
        pthread_mutex_lock(&session->mutex);
        bool active = session->active;
        Address address = session->address;
        pthread_mutex_unlock(&session->mutex);
        if (active) {
            protocol_send(&server->protocol, message, &address);
        }
    }
}

static void server_broadcast_game_state(Server *server, const bool reliable) {
    Game game;
    pthread_mutex_lock(&server->game_mutex);
    game = server->game;
    pthread_mutex_unlock(&server->game_mutex);

    char buffer[MAX_MESSAGE_SIZE] = {0};
    game_serialize(&game, buffer);
    Message message = {0};
    message.type = MESSAGE_GAME_STATE;
    message.length = (uint16_t)(2 + game.player_count * 34);
    if (reliable) {
        message.flags |= MESSAGE_FLAG_RELIABLE;
    }
    memcpy(message.content, buffer, sizeof(message.content));
    server_broadcast(server, &message);
}

static void server_send_game_state(Server *server, const Address *destination,
                                   const bool reliable) {
    Game game;
    pthread_mutex_lock(&server->game_mutex);
    game = server->game;
    pthread_mutex_unlock(&server->game_mutex);

    char buffer[MAX_MESSAGE_SIZE] = {0};
    game_serialize(&game, buffer);
    Message message = {0};
    message.type = MESSAGE_GAME_STATE;
    message.length = (uint16_t)(2 + game.player_count * 34);
    if (reliable) {
        message.flags |= MESSAGE_FLAG_RELIABLE;
    }
    memcpy(message.content, buffer, sizeof(message.content));
    server_unicast(server, destination, &message);
}

static void server_update_fsm(Server *server) {
    Time now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    bool ended_by_timeout = false;

    pthread_mutex_lock(&server->game_mutex);
    if (server->game.state == STATE_PAUSED) {
        for (size_t i = 0; i < MAX_PLAYERS; i++) {
            Session *session = &server->sessions[i];
            pthread_mutex_lock(&session->mutex);
            bool expired = session->awaiting_reconnect &&
                           (now.tv_sec > session->reconnect_deadline.tv_sec ||
                            (now.tv_sec == session->reconnect_deadline.tv_sec &&
                             now.tv_nsec >= session->reconnect_deadline.tv_nsec));
            if (expired) {
                session->awaiting_reconnect = false;
                game_remove_player(&server->game, &session->player);
                server->game.state = STATE_ENDED;
                ended_by_timeout = true;
            }
            pthread_mutex_unlock(&session->mutex);
            if (ended_by_timeout) {
                break;
            }
        }
    }
    pthread_mutex_unlock(&server->game_mutex);

    if (ended_by_timeout) {
        printf("[INFO] Game ended because the disconnected player did not reconnect in time\n");
        server_broadcast_game_state(server, true);
    }
}

static void server_update_game_physics(Server *server) {
    pthread_mutex_lock(&server->game_mutex);
    bool changed = game_update_physics(&server->game, 1.0f / GAME_TICK_RATE);
    bool game_ended = server->game.state == STATE_ENDED;
    pthread_mutex_unlock(&server->game_mutex);

    if (changed) {
        server_broadcast_game_state(server, game_ended);
    }
}

static Session *server_get_reconnectable_session(Server *server, const char *player_id) {
    pthread_mutex_lock(&server->game_mutex);
    State game_state = server->game.state;
    pthread_mutex_unlock(&server->game_mutex);
    if (game_state != STATE_PLAYING && game_state != STATE_PAUSED) {
        return NULL;
    }

    Time now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    for (size_t i = 0; i < MAX_PLAYERS; i++) {
        Session *session = &server->sessions[i];
        pthread_mutex_lock(&session->mutex);
        bool before_deadline = !session->awaiting_reconnect ||
                               now.tv_sec < session->reconnect_deadline.tv_sec ||
                               (now.tv_sec == session->reconnect_deadline.tv_sec &&
                                now.tv_nsec < session->reconnect_deadline.tv_nsec);
        bool disconnect_detected =
            session->awaiting_reconnect || (game_state == STATE_PLAYING && session->thread_started);
        bool matches = disconnect_detected && !session->active && before_deadline &&
                       strcmp(session->player.id, player_id) == 0;
        pthread_mutex_unlock(&session->mutex);
        if (matches) {
            return session;
        }
    }
    return NULL;
}

static Session *server_get_free_session(Server *server) {
    for (size_t i = 0; i < MAX_PLAYERS; i++) {
        Session *session = &server->sessions[i];
        pthread_mutex_lock(&session->mutex);
        bool available = !session->active && !session->awaiting_reconnect;
        pthread_mutex_unlock(&session->mutex);
        if (available) {
            return session;
        }
    }
    return NULL;
}

int server_init(Server *server, const Address *address) {
    int socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd < 0) {
        perror("Socket creation failed");
        return EXIT_FAILURE;
    }

    server->socket = socket_fd;

    int bind_result = bind(socket_fd, (struct sockaddr *)address, sizeof(*address));
    if (bind_result < 0) {
        perror("Bind failed");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    if (protocol_init(&server->protocol, socket_fd) != 0) {
        close(socket_fd);
        return EXIT_FAILURE;
    }

    server->game = (Game){0};
    game_init(&server->game);
    if (pthread_mutex_init(&server->game_mutex, NULL) != 0) {
        fprintf(stderr, "[ERROR] Failed to initialize game mutex\n");
        close(socket_fd);
        return EXIT_FAILURE;
    }
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (pthread_mutex_init(&server->sessions[i].mutex, NULL) != 0) {
            fprintf(stderr, "[ERROR] Failed to initialize session mutex\n");
            close(socket_fd);
            return EXIT_FAILURE;
        }
    }

    queue_init(&server->outgoing_queue, server->outgoing_queue_elements,
               sizeof(DeliverableMessage));

    server->running = true;

    return EXIT_SUCCESS;
}

void server_process_incoming(Server *server, const Address *client, const Message *request) {
    Session *session = server_get_session(server, client);
    if (session == NULL) {
        if (request->type != MESSAGE_PLAYER_CONNECT) {
            printf("[WARNING] Received message from unknown player: %s:%d\n",
                   inet_ntoa(client->sin_addr), ntohs(client->sin_port));
            return;
        }

        Player player = {0};
        const char *id_end = memchr(request->content, '\0', sizeof(request->content));
        if (id_end == NULL || id_end == request->content ||
            (size_t)(id_end - request->content) >= sizeof(player.id)) {
            Message error = message_init(MESSAGE_ERROR, "Invalid player ID");
            error.flags |= MESSAGE_FLAG_RELIABLE;
            server_unicast(server, client, &error);
            return;
        }
        memcpy(player.id, request->content, (size_t)(id_end - request->content));

        Session *reconnect_session = server_get_reconnectable_session(server, player.id);
        if (reconnect_session != NULL) {
            pthread_mutex_lock(&reconnect_session->mutex);
            Player returning_player = reconnect_session->player;
            pthread_mutex_unlock(&reconnect_session->mutex);
            if (server_session_connect(reconnect_session, &returning_player, client,
                                       server->socket, &server->protocol,
                                       &server->outgoing_queue, &server->game,
                                       &server->game_mutex) != 0) {
                Message error = message_init(MESSAGE_ERROR, "Unable to restore player session");
                error.flags |= MESSAGE_FLAG_RELIABLE;
                server_unicast(server, client, &error);
                return;
            }

            pthread_mutex_lock(&server->game_mutex);
            if (server->game.state == STATE_PAUSED) {
                server->game.state = STATE_PLAYING;
            }
            pthread_mutex_unlock(&server->game_mutex);

            char session_id[32];
            snprintf(session_id, sizeof(session_id), "%u", (unsigned int)reconnect_session->id);
            Message ack = message_init(MESSAGE_PLAYER_CONNECT_ACK, session_id);
            ack.session_id = reconnect_session->id;
            ack.flags |= MESSAGE_FLAG_RELIABLE;
            server_unicast(server, client, &ack);
            Message connected = message_init(MESSAGE_PLAYER_CONNECTED, returning_player.id);
            connected.flags |= MESSAGE_FLAG_RELIABLE;
            server_broadcast(server, &connected);
            server_broadcast_game_state(server, true);
            return;
        }

        Session *new_session = server_get_free_session(server);
        pthread_mutex_lock(&server->game_mutex);
        bool can_join = server->game.state == STATE_WAITING || server->game.state == STATE_READY;
        bool player_added = can_join && game_add_player(&server->game, &player) == 0;
        pthread_mutex_unlock(&server->game_mutex);
        if (!player_added || new_session == NULL) {
            Message error = message_init(MESSAGE_ERROR, "Cannot add player to game");
            error.flags |= MESSAGE_FLAG_RELIABLE;
            server_unicast(server, client, &error);
            if (player_added) {
                pthread_mutex_lock(&server->game_mutex);
                game_remove_player(&server->game, &player);
                pthread_mutex_unlock(&server->game_mutex);
            }
            return;
        }

        if (server_session_connect(new_session, &player, client, server->socket, &server->protocol,
                                   &server->outgoing_queue, &server->game,
                                   &server->game_mutex) != 0) {
            pthread_mutex_lock(&server->game_mutex);
            game_remove_player(&server->game, &player);
            pthread_mutex_unlock(&server->game_mutex);
            Message error = message_init(MESSAGE_ERROR, "Unable to create player session");
            error.flags |= MESSAGE_FLAG_RELIABLE;
            server_unicast(server, client, &error);
            return;
        }

        pthread_mutex_lock(&server->game_mutex);
        if (server->game.player_count == MAX_PLAYERS) {
            server->game.state = STATE_READY;
        }
        pthread_mutex_unlock(&server->game_mutex);

        char session_id[32];
        snprintf(session_id, sizeof(session_id), "%u", (unsigned int)new_session->id);
        Message ack = message_init(MESSAGE_PLAYER_CONNECT_ACK, session_id);
        ack.session_id = new_session->id;
        ack.flags |= MESSAGE_FLAG_RELIABLE;
        server_unicast(server, client, &ack);

        Message connect = message_init(MESSAGE_PLAYER_CONNECTED, new_session->player.id);
        connect.flags |= MESSAGE_FLAG_RELIABLE;
        server_broadcast(server, &connect);

        server_broadcast_game_state(server, true);
    } else {
        if (request->type == MESSAGE_PLAYER_CONNECT) {
            pthread_mutex_lock(&session->mutex);
            uint16_t session_id = session->id;
            pthread_mutex_unlock(&session->mutex);

            char session_id_text[32];
            snprintf(session_id_text, sizeof(session_id_text), "%u",
                     (unsigned int)session_id);
            Message ack = message_init(MESSAGE_PLAYER_CONNECT_ACK, session_id_text);
            ack.session_id = session_id;
            ack.flags |= MESSAGE_FLAG_RELIABLE;
            server_unicast(server, client, &ack);
            server_send_game_state(server, client, true);
        } else if (request->type == MESSAGE_PLAYER_DISCONNECT) {
            server_session_disconnect(session);
        } else {
            server_session_process(session, request);
        }
    }
}

void server_process_outgoing(Server *server) {
    while (true) {
        DeliverableMessage message;
        if (!queue_dequeue(&server->outgoing_queue, &message)) {
            break;
        }
        if (message.delivery == DELIVERY_BROADCAST) {
            server_broadcast(server, &message.message);
        } else if (message.delivery == DELIVERY_UNICAST) {
            server_unicast(server, &message.target, &message.message);
        }
    }
}

int main(int argc, char *argv[]) {
    if ((argc > 1 && strcmp(argv[1], "-h") == 0) || argc < 3) {
        printf("Usage: %s -p <server_port>\n", argv[0]);
        return EXIT_SUCCESS;
    }

    char *server_port = argv[2];

    Address server_address = {0};
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = INADDR_ANY;
    server_address.sin_port = htons(atoi(server_port));

    Server server = {0};
    if (server_init(&server, &server_address) != EXIT_SUCCESS) {
        return EXIT_FAILURE;
    }

    char server_ip[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &server_address.sin_addr, server_ip, sizeof(server_ip)) == NULL) {
        perror("Failed to get server IP address");
        close(server.socket);
        return EXIT_FAILURE;
    }

    printf("[INFO] Server is running on %s:%s\n", server_ip, server_port);

    Time last_physics_tick;
    clock_gettime(CLOCK_MONOTONIC, &last_physics_tick);
    while (server.running) {
        server_update_fsm(&server);

        Address client = {0};
        Message request = {0};

        Result receive_result = protocol_receive(&server.protocol, &request, &client);
        if (receive_result == RESULT_MESSAGE ||
            (receive_result == RESULT_DUPLICATE && request.type == MESSAGE_PLAYER_CONNECT)) {
            server_process_incoming(&server, &client, &request);
        }

        server_process_outgoing(&server);

        Time now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double elapsed = (now.tv_sec - last_physics_tick.tv_sec) +
                         (now.tv_nsec - last_physics_tick.tv_nsec) / 1e9;
        if (elapsed >= 1.0 / GAME_TICK_RATE) {
            server_update_game_physics(&server);
            last_physics_tick = now;
        }
    }

    protocol_destroy(&server.protocol);
    close(server.socket);
    printf("Server has stopped.\n");
    return 0;
}