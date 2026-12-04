#include "include/game.h"
#include "include/protocol.h"
#include "include/queue.h"
#include <arpa/inet.h>
#include <errno.h>
#include <linux/input.h>
#include <netdb.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

typedef enum { STATUS_CONNECTING, STATUS_CONNECTED, STATUS_DISCONNECTED, STATUS_ERRORED } Status;

typedef struct {
    bool running;
    bool verbose;
    int socket;
    Protocol protocol;
    Address server;
    Game game;

    Status status;
    char id[MAX_PLAYER_ID_LENGTH];

    pthread_t network_handler;
    pthread_t input_handler;
    pthread_mutex_t mutex;
    pthread_cond_t condition;

    char input_queue_elements[QUEUE_CAPACITY];
    Queue input_queue;
} Client;

static void client_debug(const Client *client, const char *format, ...) {
    if (!client->verbose) {
        return;
    }

    va_list args;
    va_start(args, format);
    fputs("[DEBUG] ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
}

bool client_running(Client *client) {
    pthread_mutex_lock(&client->mutex);
    bool running = client->running;
    pthread_mutex_unlock(&client->mutex);
    return running;
}

void client_stop(Client *client) {
    pthread_mutex_lock(&client->mutex);
    client->running = false;
    pthread_mutex_unlock(&client->mutex);
}

void client_get_status(Client *client, Status *status) {
    pthread_mutex_lock(&client->mutex);
    *status = client->status;
    pthread_mutex_unlock(&client->mutex);
}

void client_set_status(Client *client, const Status status) {
    pthread_mutex_lock(&client->mutex);
    client->status = status;
    pthread_mutex_unlock(&client->mutex);
}

static void client_handle_server_error(Client *client, const Message *message) {
    printf("[ERROR] Server error: %.*s\n", message->length, message->content);
    client_set_status(client, STATUS_ERRORED);
    client_stop(client);
}

void client_get_game(Client *client, Game *game) {
    pthread_mutex_lock(&client->mutex);
    *game = client->game;
    pthread_mutex_unlock(&client->mutex);
}

void client_set_game(Client *client, const Game *game) {
    pthread_mutex_lock(&client->mutex);
    client->game = *game;
    pthread_mutex_unlock(&client->mutex);
}

void *client_network_handler(void *arg) {
    Client *client = (Client *)arg;

    char server_ip[INET_ADDRSTRLEN];
    const char *server_address =
        inet_ntop(AF_INET, &client->server.sin_addr, server_ip, sizeof(server_ip)) == NULL
            ? "<invalid IPv4 address>"
            : server_ip;
    client_debug(client, "Connection thread started for player '%s'; destination is %s:%u",
                 client->id, server_address, ntohs(client->server.sin_port));

    Message connect_request = message_init(MESSAGE_PLAYER_CONNECT, client->id);
    connect_request.flags |= MESSAGE_FLAG_RELIABLE;
    client_debug(client, "Sending PLAYER_CONNECT (type=%u, %zu-byte datagram)",
                 connect_request.type, sizeof(connect_request));
    Result send_result = protocol_send(&client->protocol, &connect_request, &client->server);
    client_debug(client, "PLAYER_CONNECT send result: %d%s", send_result,
                 send_result == RESULT_SENT
                     ? " (accepted by local socket; this does not confirm delivery)"
                     : " (send failed)");

    Message connect_response;
    client_debug(client, "Waiting for PLAYER_CONNECT_ACK with %d-second retry intervals",
                 PROTOCOL_TIMEOUT_SECONDS);
    Result connection_result = protocol_wait(&client->protocol, &connect_response, &client->server,
                                             MESSAGE_PLAYER_CONNECT_ACK, PROTOCOL_TIMEOUT_SECONDS);
    client_debug(client, "PLAYER_CONNECT_ACK wait result: %d", connection_result);

    if (connection_result == RESULT_MESSAGE && connect_response.type == MESSAGE_ERROR) {
        client_handle_server_error(client, &connect_response);
        return NULL;
    }
    if (connection_result < 0) {
        client_set_status(client, STATUS_ERRORED);
        printf("[ERROR] Unable to connect to server\n");
        client_stop(client);
        return NULL;
    }
    client_debug(client, "Received PLAYER_CONNECT_ACK with session ID %u",
                 connect_response.session_id);

    Message game_response;
    client_debug(client, "Waiting for initial GAME_STATE with %d-second retry intervals",
                 PROTOCOL_TIMEOUT_SECONDS);
    Result game_result = protocol_wait(&client->protocol, &game_response, &client->server,
                                       MESSAGE_GAME_STATE, PROTOCOL_TIMEOUT_SECONDS);
    client_debug(client, "Initial GAME_STATE wait result: %d", game_result);

    if (game_result == RESULT_MESSAGE && game_response.type == MESSAGE_ERROR) {
        client_handle_server_error(client, &game_response);
        return NULL;
    }
    if (game_result < 0) {
        client_set_status(client, STATUS_ERRORED);
        printf("[ERROR] Unable to get game state from server\n");
        client_stop(client);
        return NULL;
    }
    client_debug(client, "Received initial GAME_STATE; validating payload");

    client_set_status(client, STATUS_CONNECTED);

    Game game;
    if (!game_deserialize(&game, game_response.content)) {
        fprintf(stderr, "[ERROR] Invalid game state received from server\n");
        client_set_status(client, STATUS_ERRORED);
        client_stop(client);
        return NULL;
    }
    client_set_game(client, &game);
    client_debug(client, "Connected; initial game state=%d, player count=%zu", game.state,
                 game.player_count);

    while (client_running(client)) {
        Message message;
        Result result = protocol_receive(&client->protocol, &message, &client->server);

        if (result == RESULT_MESSAGE) {
            switch (message.type) {
            case MESSAGE_GAME_STATE: {
                Game game;
                if (!game_deserialize(&game, message.content)) {
                    fprintf(stderr, "[ERROR] Invalid game state received from server\n");
                    client_set_status(client, STATUS_ERRORED);
                    client_stop(client);
                    break;
                }
                client_set_game(client, &game);
                break;
            }
            case MESSAGE_PLAYER_DISCONNECTED: {
                break;
            }
            case MESSAGE_PING: {
                Message pong = message_init(MESSAGE_PONG, "Pong");
                protocol_send(&client->protocol, &pong, &client->server);
                break;
            }
            case MESSAGE_ERROR: {
                client_handle_server_error(client, &message);
                break;
            }
            default:
                break;
            }
        }
    }

    Status status;
    client_get_status(client, &status);
    if (status != STATUS_ERRORED) {
        client_set_status(client, STATUS_DISCONNECTED);
    }

    Message disconnect = message_init(MESSAGE_PLAYER_DISCONNECT, "Disconnecting");
    disconnect.flags |= MESSAGE_FLAG_RELIABLE;
    Result disconnect_result = protocol_send_wait_ack(
        &client->protocol, &disconnect, &client->server, PROTOCOL_TIMEOUT_SECONDS);
    client_debug(client, "PLAYER_DISCONNECT completion result: %d", disconnect_result);

    return NULL;
}

void *client_input_handler(void *arg) {
    Client *client = (Client *)arg;

    struct termios original;
    struct termios modified;

    if (tcgetattr(STDIN_FILENO, &original) == -1) {
        perror("tcgetattr");
        return NULL;
    }

    modified = original;
    modified.c_lflag &= ~(ICANON | ECHO);
    modified.c_cc[VMIN] = 0;
    modified.c_cc[VTIME] = 1;

    if (tcsetattr(STDIN_FILENO, TCSANOW, &modified) == -1) {
        perror("tcsetattr");
        return NULL;
    }

    while (client_running(client)) {
        char input;
        ssize_t bytes = read(STDIN_FILENO, &input, 1);
        if (bytes == 1) {
            pthread_mutex_lock(&client->mutex);
            queue_enqueue(&client->input_queue, &input);
            pthread_mutex_unlock(&client->mutex);
        }
    }

    tcsetattr(STDIN_FILENO, TCSANOW, &original);

    return NULL;
}

int client_resolve_address(const char *server_name, const char *server_port, Address *server,
                           bool verbose) {
    if (verbose) {
        fprintf(stderr, "[DEBUG] Resolving server hostname %s on UDP port %s\n", server_name,
                server_port);
    }

    struct addrinfo hints = {0};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;

    struct addrinfo *result = NULL;
    int status = getaddrinfo(server_name, server_port, &hints, &result);
    if (status != 0) {
        fprintf(stderr, "[ERROR] Failed to resolve server address: %s\n", gai_strerror(status));
        return EXIT_FAILURE;
    }

    *server = *(struct sockaddr_in *)result->ai_addr;
    freeaddrinfo(result);

    if (verbose) {
        char server_ip[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &server->sin_addr, server_ip, sizeof(server_ip)) == NULL) {
            perror("[ERROR] Failed to format resolved server address");
            return EXIT_FAILURE;
        }
        fprintf(stderr, "[DEBUG] Resolved UDP destination: %s:%u\n", server_ip,
                ntohs(server->sin_port));
    }

    return EXIT_SUCCESS;
}

int client_init(Client *client, Address *server, bool verbose) {
    pthread_mutex_init(&client->mutex, NULL);
    pthread_cond_init(&client->condition, NULL);

    client->running = true;
    client->verbose = verbose;
    client->server = *server;

    client_debug(client, "Creating UDP/IPv4 socket");
    int socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd == -1) {
        client_debug(client, "socket() failed: %s", strerror(errno));
        printf("[ERROR] Socket failed\n");
        return EXIT_FAILURE;
    }

    client->socket = socket_fd;
    if (protocol_init(&client->protocol, socket_fd) != 0) {
        close(socket_fd);
        return EXIT_FAILURE;
    }
    client_debug(client, "UDP socket created (fd=%d)", socket_fd);

    char player_id[MAX_PLAYER_ID_LENGTH];
    client_debug(client, "Reading player ID from standard input");
    printf("Enter player id: ");
    if (fflush(stdout) == EOF) {
        perror("[ERROR] Failed to display player ID prompt");
        close(socket_fd);
        return EXIT_FAILURE;
    }
    client_debug(client, "Waiting for player ID input; type an ID and press Enter");
    if (fgets(player_id, sizeof(player_id), stdin) == NULL) {
        if (feof(stdin)) {
            client_debug(client, "Standard input reached EOF before a player ID was read");
        } else if (ferror(stdin)) {
            client_debug(client, "Reading player ID failed: %s", strerror(errno));
        }
        printf("[ERROR] Bad input\n");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    player_id[strcspn(player_id, "\n")] = 0;
    if (player_id[0] == '\0') {
        printf("[ERROR] Player ID cannot be empty\n");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    strncpy(client->id, player_id, sizeof(client->id) - 1);
    client->id[sizeof(client->id) - 1] = '\0';
    client_debug(client, "Player ID set to '%s'", client->id);

    client_debug(client, "Starting network handler thread");
    if (pthread_create(&client->network_handler, NULL, client_network_handler, client) != 0) {
        printf("[ERROR] Failed to create network listener thread\n");
        close(client->socket);
        return EXIT_FAILURE;
    }

    queue_init(&client->input_queue, &client->input_queue_elements, sizeof(char));

    client_debug(client, "Starting terminal input handler thread");
    if (pthread_create(&client->input_handler, NULL, client_input_handler, client) != 0) {
        printf("[ERROR] Failed to create input listener thread\n");
        close(client->socket);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

typedef struct {
    int width;
    int height;

    char *previous_screen;
    char *current_screen;
} Terminal;

void terminal_init(Terminal *terminal, int width, int height, char *previous_screen,
                   char *current_screen) {

    terminal->width = width;
    terminal->height = height;

    memset(previous_screen, ' ', width * height);
    memset(current_screen, 0, width * height);

    terminal->previous_screen = previous_screen;
    terminal->current_screen = current_screen;

    printf("\033[2J");
    printf("\033[H");
    printf("\033[?25l");

    fflush(stdout);
}

void terminal_clear() {
    printf("\033[2J");
    printf("\033[H");
    printf("\033[?25h");
    fflush(stdout);
}

static void terminal_set_cell(Terminal *terminal, const int x, const int y, const char value) {
    if (x >= 0 && x < terminal->width && y >= 0 && y < terminal->height) {
        terminal->current_screen[y * terminal->width + x] = value;
    }
}

static void terminal_draw_text(Terminal *terminal, int x, const int y, const char *text) {
    for (size_t i = 0; text[i] != '\0'; i++, x++) {
        terminal_set_cell(terminal, x, y, text[i]);
    }
}

static int terminal_view_start(const int player_position, const int view_size, const int map_size) {
    int start = player_position - view_size / 2;
    if (start < 0) {
        return 0;
    }
    if (start + view_size > map_size) {
        return map_size - view_size;
    }
    return start;
}

void terminal_render(Terminal *terminal, Client *client) {
    if (terminal->width < 3 || terminal->height < 5) {
        return;
    }

    memset(terminal->current_screen, ' ', terminal->width * terminal->height);

    for (int x = 0; x < terminal->width; x++) {
        terminal_set_cell(terminal, x, 0, '-');
        terminal_set_cell(terminal, x, terminal->height - 1, '-');
    }
    for (int y = 0; y < terminal->height; y++) {
        terminal_set_cell(terminal, 0, y, '|');
        terminal_set_cell(terminal, terminal->width - 1, y, '|');
    }
    terminal_set_cell(terminal, 0, 0, '+');
    terminal_set_cell(terminal, terminal->width - 1, 0, '+');
    terminal_set_cell(terminal, 0, terminal->height - 1, '+');
    terminal_set_cell(terminal, terminal->width - 1, terminal->height - 1, '+');

    char header[64];

    Status status;
    client_get_status(client, &status);

    char client_status[16];
    switch (status) {
    case STATUS_CONNECTING:
        snprintf(client_status, sizeof(client_status), "Connecting");
        break;
    case STATUS_CONNECTED:
        snprintf(client_status, sizeof(client_status), "Connected");
        break;
    case STATUS_DISCONNECTED:
        snprintf(client_status, sizeof(client_status), "Disconnected");
        break;
    case STATUS_ERRORED:
        snprintf(client_status, sizeof(client_status), "Error");
        break;
    default:
        snprintf(client_status, sizeof(client_status), "Unknown");
        break;
    }

    Game game;
    client_get_game(client, &game);

    const char *instructions;
    const char *center_text = NULL;
    switch (game.state) {
    case STATE_WAITING:
        center_text = "Waiting for player";
        instructions = "Q quit";
        break;
    case STATE_READY:
        center_text = "Ready to start";
        instructions = "Enter start | Q quit";
        break;
    case STATE_PLAYING:
        instructions = "A/D move | Space jump | Q quit";
        break;
    case STATE_PAUSED:
        center_text = "Waiting for player to reconnect";
        instructions = "Q quit";
        break;
    case STATE_ENDED:
        center_text = "Game ended";
        instructions = "Enter reset | Q quit";
        break;
    default:
        center_text = "Unknown game state";
        instructions = "Q quit";
        break;
    }

    snprintf(header, sizeof(header), "Terminal Tower | %s | %s", client_status, instructions);
    terminal_draw_text(terminal, (terminal->width - (int)strlen(header)) / 2, 1, header);
    for (int x = 1; x < terminal->width - 1; x++) {
        terminal_set_cell(terminal, x, 2, '-');
    }

    if (game.state == STATE_PLAYING) {
        const int map_top = 4;
        const int view_width =
            terminal->width - 2 < GAME_MAP_WIDTH ? terminal->width - 2 : GAME_MAP_WIDTH;
        const int view_height = terminal->height - map_top - 1 < GAME_MAP_HEIGHT
                                    ? terminal->height - map_top - 1
                                    : GAME_MAP_HEIGHT;
        if (view_width > 0 && view_height > 0) {
            int player_x = GAME_MAP_WIDTH / 2;
            int player_y = GAME_MAP_HEIGHT / 2;
            for (size_t i = 0; i < game.player_count; i++) {
                if (strcmp(game.players[i].id, client->id) == 0) {
                    player_x = game.players[i].x;
                    player_y = game.players[i].y;
                    break;
                }
            }

            const int map_left = terminal_view_start(player_x, view_width, GAME_MAP_WIDTH);
            const int map_row = terminal_view_start(player_y, view_height, GAME_MAP_HEIGHT);
            for (int y = 0; y < view_height; y++) {
                for (int x = 0; x < view_width; x++) {
                    char tile = game.map.tiles[(map_row + y) * GAME_MAP_WIDTH + map_left + x];
                    terminal_set_cell(terminal, x + 1, map_top + y, tile);
                }
            }

            for (size_t i = 0; i < game.player_count; i++) {
                const Player *player = &game.players[i];
                char marker = strcmp(player->id, client->id) == 0 ? '@' : 'O';
                int screen_x = player->x - map_left + 1;
                int screen_y = player->y - map_row + map_top;
                terminal_set_cell(terminal, screen_x, screen_y, marker);
            }
        }
    } else {
        int body_center_y = (3 + terminal->height - 2) / 2;
        int text_x = (terminal->width - (int)strlen(center_text)) / 2;
        terminal_draw_text(terminal, text_x, body_center_y, center_text);
    }

    for (int y = 0; y < terminal->height; y++) {
        for (int x = 0; x < terminal->width; x++) {
            int index = y * terminal->width + x;
            if (terminal->current_screen[index] != terminal->previous_screen[index]) {
                printf("\033[%d;%dH", y + 1, x + 1);
                putchar(terminal->current_screen[index]);
                terminal->previous_screen[index] = terminal->current_screen[index];
            }
        }
    }

    fflush(stdout);
}

int main(int argc, char *argv[]) {
    const char *server_name = NULL;
    const char *server_port = NULL;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s -i <server_name> -p <server_port> [-v]\n", argv[0]);
            return EXIT_SUCCESS;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            server_name = argv[++i];
        } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            server_port = argv[++i];
        } else {
            fprintf(stderr, "Usage: %s -i <server_name> -p <server_port> [-v]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (server_name == NULL || server_port == NULL) {
        fprintf(stderr, "Usage: %s -i <server_name> -p <server_port> [-v]\n", argv[0]);
        return EXIT_FAILURE;
    }

    Address server = {0};
    if (client_resolve_address(server_name, server_port, &server, verbose) != EXIT_SUCCESS) {
        return EXIT_FAILURE;
    }

    Client client = {0};
    if (client_init(&client, &server, verbose) != EXIT_SUCCESS) {
        return EXIT_FAILURE;
    }

    client_debug(&client, "Querying terminal dimensions");
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == -1) {
        printf("[ERROR] Failed to get terminal size\n");
        return EXIT_FAILURE;
    }

    Terminal terminal = {0};
    char previous_screen[size.ws_col * size.ws_row];
    char current_screen[size.ws_col * size.ws_row];
    terminal_init(&terminal, size.ws_col, size.ws_row, previous_screen, current_screen);
    client_debug(&client, "Terminal initialized (%u columns x %u rows)", size.ws_col,
                 size.ws_row);

    while (client_running(&client)) {
        /**
         * 1. Process all messages (network)
         */

        /**
         * 2. Process all events (input)
         */
        while (true) {
            char input;
            if (!queue_dequeue(&client.input_queue, &input)) {
                break;
            }

            switch (input) {
            case 'a':
            case 'd': {
                Game game;
                client_get_game(&client, &game);
                if (game.state == STATE_PLAYING) {
                    const char *direction = input == 'a' ? "left" : "right";
                    Message message = message_init(MESSAGE_PLAYER_MOVE, direction);
                    protocol_send(&client.protocol, &message, &client.server);
                }
                break;
            }
            case ' ': {
                Game game;
                client_get_game(&client, &game);
                if (game.state == STATE_PLAYING) {
                    Message message = message_init(MESSAGE_PLAYER_JUMP, "jump");
                    protocol_send(&client.protocol, &message, &client.server);
                }
                break;
            }
            case '\n': {
                Game game;
                client_get_game(&client, &game);
                if (game.state == STATE_READY || game.state == STATE_ENDED) {
                    Message message = message_init(MESSAGE_GAME_START, "start");
                    message.flags |= MESSAGE_FLAG_RELIABLE;
                    protocol_send(&client.protocol, &message, &client.server);
                }
                break;
            }
            case 'q':
                client_stop(&client);
                break;
            default:
                break;
            }
        }
        /**
         * 3. Update game state
         */

        /**
         * 4. Render game
         */
        terminal_render(&terminal, &client);

        /**
         * 5. Wait for next frame ~30 FPS.
         */
        usleep(33333);
    }

    /**
     * Cleanup
     */
    pthread_join(client.network_handler, NULL);
    pthread_join(client.input_handler, NULL);

    terminal_clear();

    queue_destroy(&client.input_queue);
    protocol_destroy(&client.protocol);
    close(client.socket);

    return EXIT_SUCCESS;
}
