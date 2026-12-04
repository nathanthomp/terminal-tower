#include "include/protocol.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>

#define PROTOCOL_RETRY_INTERVAL_SECONDS 5
#define PROTOCOL_RECEIVED_EXPIRY_SECONDS 120

static struct timespec protocol_now(void) {
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now;
}

static struct timespec protocol_add_seconds(struct timespec time, const int seconds) {
    time.tv_sec += seconds;
    return time;
}

static bool protocol_time_reached(const struct timespec now, const struct timespec deadline) {
    return now.tv_sec > deadline.tv_sec ||
           (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec);
}

static Message message_deserialize(const char *buffer) {
    Message message = {0};
    message.type = (uint8_t)buffer[0];
    message.session_id = ((uint16_t)(uint8_t)buffer[1] << 8) | (uint8_t)buffer[2];
    message.flags = (uint8_t)buffer[3];
    message.sequence_number = ((uint16_t)(uint8_t)buffer[4] << 8) | (uint8_t)buffer[5];
    message.length = ((uint16_t)(uint8_t)buffer[6] << 8) | (uint8_t)buffer[7];
    memcpy(message.content, buffer + 8, sizeof(message.content));
    return message;
}

static void message_serialize(const Message *message, char *buffer) {
    memset(buffer, 0, MAX_MESSAGE_SIZE);
    buffer[0] = (char)message->type;
    buffer[1] = (char)((message->session_id >> 8) & 0xFF);
    buffer[2] = (char)(message->session_id & 0xFF);
    buffer[3] = (char)message->flags;
    buffer[4] = (char)((message->sequence_number >> 8) & 0xFF);
    buffer[5] = (char)(message->sequence_number & 0xFF);
    buffer[6] = (char)((message->length >> 8) & 0xFF);
    buffer[7] = (char)(message->length & 0xFF);
    memcpy(buffer + 8, message->content, sizeof(message->content));
}

static bool protocol_same_address(const Address *left, const Address *right) {
    return left->sin_family == right->sin_family &&
           left->sin_addr.s_addr == right->sin_addr.s_addr &&
           left->sin_port == right->sin_port;
}

static bool protocol_pending_matches(const ProtocolPending *pending, const Message *message,
                                     const Address *source) {
    return pending->active && pending->sequence_number == message->sequence_number &&
           pending->session_id == message->session_id &&
           protocol_same_address(&pending->destination, source);
}

static void protocol_send_ack(Protocol *protocol, const Message *received,
                              const Address *destination) {
    Message ack = {0};
    ack.type = MESSAGE_ACK;
    ack.session_id = received->session_id;
    ack.sequence_number = received->sequence_number;

    char packet[MAX_MESSAGE_SIZE];
    message_serialize(&ack, packet);
    if (sendto(protocol->socket_fd, packet, sizeof(packet), 0,
               (const struct sockaddr *)destination, sizeof(*destination)) < 0) {
        perror("[ERROR] Failed to send protocol ACK");
    }
}

static void protocol_process_ack(Protocol *protocol, const Message *message,
                                const Address *source) {
    pthread_mutex_lock(&protocol->mutex);
    for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
        ProtocolPending *pending = &protocol->pending[i];
        if (!protocol_pending_matches(pending, message, source)) {
            continue;
        }
        pending->active = false;
        pending->acknowledged = true;
        if (!pending->wait_for_ack) {
            memset(pending, 0, sizeof(*pending));
        }
        break;
    }
    pthread_mutex_unlock(&protocol->mutex);
}

static bool protocol_seen_before(Protocol *protocol, const Message *message,
                                 const Address *source, const struct timespec now) {
    bool duplicate = false;
    pthread_mutex_lock(&protocol->mutex);
    for (size_t i = 0; i < PROTOCOL_RECENT_MESSAGES; i++) {
        ProtocolReceived *received = &protocol->received[i];
        if (!received->active) {
            continue;
        }
        if (protocol_time_reached(now, protocol_add_seconds(
                                               received->received_at,
                                               PROTOCOL_RECEIVED_EXPIRY_SECONDS))) {
            received->active = false;
            continue;
        }
        if (received->sequence_number == message->sequence_number &&
            received->session_id == message->session_id &&
            protocol_same_address(&received->source, source)) {
            duplicate = true;
            break;
        }
    }

    if (!duplicate) {
        ProtocolReceived *received =
            &protocol->received[protocol->next_received_index++ % PROTOCOL_RECENT_MESSAGES];
        received->active = true;
        received->sequence_number = message->sequence_number;
        received->session_id = message->session_id;
        received->source = *source;
        received->received_at = now;
    }
    pthread_mutex_unlock(&protocol->mutex);
    return duplicate;
}

static void protocol_service(Protocol *protocol) {
    struct {
        char packet[MAX_MESSAGE_SIZE];
        Address destination;
        uint16_t sequence_number;
        bool retry;
        bool failed;
    } actions[PROTOCOL_MAX_PENDING];
    size_t action_count = 0;
    struct timespec now = protocol_now();

    pthread_mutex_lock(&protocol->mutex);
    for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
        ProtocolPending *pending = &protocol->pending[i];
        if (!pending->active || !protocol_time_reached(now, pending->deadline)) {
            continue;
        }

        actions[action_count].destination = pending->destination;
        actions[action_count].sequence_number = pending->sequence_number;
        if (pending->transmissions < PROTOCOL_MAX_RETRANSMISSIONS + 1) {
            pending->transmissions++;
            pending->deadline = protocol_add_seconds(now, PROTOCOL_RETRY_INTERVAL_SECONDS);
            memcpy(actions[action_count].packet, pending->packet, MAX_MESSAGE_SIZE);
            actions[action_count].retry = true;
            actions[action_count].failed = false;
        } else {
            pending->active = false;
            pending->failed = true;
            if (!pending->wait_for_ack) {
                memset(pending, 0, sizeof(*pending));
            }
            actions[action_count].retry = false;
            actions[action_count].failed = true;
        }
        action_count++;
    }
    pthread_mutex_unlock(&protocol->mutex);

    for (size_t i = 0; i < action_count; i++) {
        if (actions[i].retry &&
            sendto(protocol->socket_fd, actions[i].packet, MAX_MESSAGE_SIZE, 0,
                   (const struct sockaddr *)&actions[i].destination,
                   sizeof(actions[i].destination)) < 0) {
            perror("[ERROR] Failed to retransmit reliable message");
        } else if (actions[i].failed) {
            fprintf(stderr, "[ERROR] Reliable message %u timed out after %u transmissions\n",
                    actions[i].sequence_number, PROTOCOL_MAX_RETRANSMISSIONS + 1);
        }
    }
}

Message message_init(const Type type, const char *content) {
    Message message = {0};
    message.type = (uint8_t)type;
    if (content != NULL) {
        size_t length = strnlen(content, sizeof(message.content) - 1);
        memcpy(message.content, content, length);
        message.content[length] = '\0';
        message.length = (uint16_t)(length + 1);
    }
    return message;
}

int protocol_init(Protocol *protocol, const int socket_fd) {
    memset(protocol, 0, sizeof(*protocol));
    protocol->socket_fd = socket_fd;
    protocol->next_sequence_number = 1;
    if (pthread_mutex_init(&protocol->mutex, NULL) != 0) {
        fprintf(stderr, "[ERROR] Failed to initialize protocol mutex\n");
        return -1;
    }
    protocol->initialized = true;
    return 0;
}

void protocol_destroy(Protocol *protocol) {
    if (protocol->initialized) {
        pthread_mutex_destroy(&protocol->mutex);
        protocol->initialized = false;
    }
}

Result protocol_send(Protocol *protocol, Message *message, const Address *destination) {
    if (message->length > sizeof(message->content)) {
        fprintf(stderr, "[ERROR] Message payload exceeds protocol limit\n");
        return RESULT_ERROR;
    }

    char packet[MAX_MESSAGE_SIZE];
    ProtocolPending *pending = NULL;
    if (message->flags & MESSAGE_FLAG_RELIABLE) {
        pthread_mutex_lock(&protocol->mutex);
        for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
            if (!protocol->pending[i].active && !protocol->pending[i].wait_for_ack) {
                pending = &protocol->pending[i];
                break;
            }
        }
        if (pending == NULL) {
            pthread_mutex_unlock(&protocol->mutex);
            fprintf(stderr, "[ERROR] Reliable-message queue is full\n");
            return RESULT_ERROR;
        }
        message->sequence_number = protocol->next_sequence_number++;
        if (protocol->next_sequence_number == 0) {
            protocol->next_sequence_number = 1;
        }
        message_serialize(message, packet);
        memset(pending, 0, sizeof(*pending));
        pending->active = true;
        pending->sequence_number = message->sequence_number;
        pending->session_id = message->session_id;
        pending->transmissions = 1;
        pending->deadline = protocol_add_seconds(protocol_now(),
                                                 PROTOCOL_RETRY_INTERVAL_SECONDS);
        pending->destination = *destination;
        memcpy(pending->packet, packet, sizeof(packet));

        ssize_t bytes_sent =
            sendto(protocol->socket_fd, packet, sizeof(packet), 0,
                   (const struct sockaddr *)destination, sizeof(*destination));
        if (bytes_sent < 0) {
            memset(pending, 0, sizeof(*pending));
            pthread_mutex_unlock(&protocol->mutex);
            perror("[ERROR] Failed to send reliable message");
            return RESULT_ERROR;
        }
        pthread_mutex_unlock(&protocol->mutex);
        return RESULT_SENT;
    }

    message->sequence_number = 0;
    message_serialize(message, packet);
    ssize_t bytes_sent =
        sendto(protocol->socket_fd, packet, sizeof(packet), 0,
               (const struct sockaddr *)destination, sizeof(*destination));
    if (bytes_sent < 0) {
        perror("[ERROR] Failed to send message");
        return RESULT_ERROR;
    }
    return RESULT_SENT;
}

Result protocol_receive(Protocol *protocol, Message *message, Address *source) {
    protocol_service(protocol);

    char buffer[MAX_MESSAGE_SIZE] = {0};
    Address source_address = {0};
    socklen_t address_length = sizeof(source_address);
    ssize_t bytes_received =
        recvfrom(protocol->socket_fd, buffer, sizeof(buffer), MSG_DONTWAIT,
                 (struct sockaddr *)&source_address, &address_length);
    if (bytes_received < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return RESULT_NOTHING;
        }
        perror("[ERROR] Failed to receive message");
        return RESULT_ERROR;
    }
    if (bytes_received < 8) {
        fprintf(stderr, "[ERROR] Received truncated protocol header\n");
        return RESULT_ERROR;
    }

    Message incoming = message_deserialize(buffer);
    size_t payload_bytes = (size_t)bytes_received - 8;
    if (incoming.length > sizeof(incoming.content) || incoming.length > payload_bytes) {
        fprintf(stderr, "[ERROR] Received invalid protocol payload length\n");
        return RESULT_ERROR;
    }

    if (source != NULL) {
        *source = source_address;
    }
    if (incoming.type == MESSAGE_ACK) {
        protocol_process_ack(protocol, &incoming, &source_address);
        return RESULT_NOTHING;
    }
    if (incoming.flags & MESSAGE_FLAG_RELIABLE) {
        protocol_send_ack(protocol, &incoming, &source_address);
        if (protocol_seen_before(protocol, &incoming, &source_address, protocol_now())) {
            *message = incoming;
            return RESULT_DUPLICATE;
        }
    }

    *message = incoming;
    return RESULT_MESSAGE;
}

static int protocol_wait_for_activity(Protocol *protocol, const int milliseconds) {
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(protocol->socket_fd, &read_set);
    struct timeval timeout = {
        .tv_sec = milliseconds / 1000,
        .tv_usec = (milliseconds % 1000) * 1000,
    };
    int result = select(protocol->socket_fd + 1, &read_set, NULL, NULL, &timeout);
    if (result < 0) {
        if (errno == EINTR) {
            return 0;
        }
        perror("[ERROR] Failed waiting for protocol packet");
        return -1;
    }
    return result;
}

static void protocol_clear_waiting_ack(Protocol *protocol, const uint16_t sequence_number) {
    pthread_mutex_lock(&protocol->mutex);
    for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
        ProtocolPending *entry = &protocol->pending[i];
        if (entry->wait_for_ack && entry->sequence_number == sequence_number) {
            memset(entry, 0, sizeof(*entry));
            break;
        }
    }
    pthread_mutex_unlock(&protocol->mutex);
}

Result protocol_wait(Protocol *protocol, Message *message, Address *source, const Type type,
                     const int timeout) {
    if (timeout <= 0) {
        return RESULT_ERROR;
    }
    struct timespec deadline =
        protocol_add_seconds(protocol_now(), timeout * (PROTOCOL_MAX_RETRANSMISSIONS + 1));

    while (!protocol_time_reached(protocol_now(), deadline)) {
        protocol_service(protocol);
        if (protocol_wait_for_activity(protocol, 100) < 0) {
            return RESULT_ERROR;
        }
        Result result = protocol_receive(protocol, message, source);
        if (result == RESULT_ERROR) {
            return result;
        }
        if (result == RESULT_MESSAGE &&
            (message->type == type || message->type == MESSAGE_ERROR || type == MESSAGE_ANY)) {
            return RESULT_MESSAGE;
        }
    }
    return RESULT_TIMEOUT;
}

Result protocol_send_wait_ack(Protocol *protocol, Message *message,
                             const Address *destination, const int timeout) {
    if (!(message->flags & MESSAGE_FLAG_RELIABLE) || timeout <= 0 ||
        message->length > sizeof(message->content)) {
        return RESULT_ERROR;
    }

    pthread_mutex_lock(&protocol->mutex);
    ProtocolPending *pending = NULL;
    for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
        if (!protocol->pending[i].active && !protocol->pending[i].wait_for_ack) {
            pending = &protocol->pending[i];
            break;
        }
    }
    if (pending == NULL) {
        pthread_mutex_unlock(&protocol->mutex);
        fprintf(stderr, "[ERROR] Reliable-message queue is full\n");
        return RESULT_ERROR;
    }
    message->sequence_number = protocol->next_sequence_number++;
    if (protocol->next_sequence_number == 0) {
        protocol->next_sequence_number = 1;
    }
    message_serialize(message, pending->packet);
    pending->active = true;
    pending->wait_for_ack = true;
    pending->sequence_number = message->sequence_number;
    pending->session_id = message->session_id;
    pending->transmissions = 1;
    pending->deadline = protocol_add_seconds(protocol_now(), PROTOCOL_RETRY_INTERVAL_SECONDS);
    pending->destination = *destination;
    ssize_t bytes_sent =
        sendto(protocol->socket_fd, pending->packet, MAX_MESSAGE_SIZE, 0,
               (const struct sockaddr *)destination, sizeof(*destination));
    if (bytes_sent < 0) {
        memset(pending, 0, sizeof(*pending));
        pthread_mutex_unlock(&protocol->mutex);
        perror("[ERROR] Failed to send reliable message");
        return RESULT_ERROR;
    }
    uint16_t sequence_number = pending->sequence_number;
    pthread_mutex_unlock(&protocol->mutex);

    struct timespec deadline =
        protocol_add_seconds(protocol_now(), timeout * (PROTOCOL_MAX_RETRANSMISSIONS + 1));
    while (!protocol_time_reached(protocol_now(), deadline)) {
        pthread_mutex_lock(&protocol->mutex);
        bool acknowledged = false;
        bool failed = true;
        for (size_t i = 0; i < PROTOCOL_MAX_PENDING; i++) {
            ProtocolPending *entry = &protocol->pending[i];
            if (entry->wait_for_ack && entry->sequence_number == sequence_number) {
                acknowledged = entry->acknowledged;
                failed = entry->failed;
                break;
            }
        }
        pthread_mutex_unlock(&protocol->mutex);
        if (acknowledged || failed) {
            protocol_clear_waiting_ack(protocol, sequence_number);
            return acknowledged ? RESULT_SENT : RESULT_TIMEOUT;
        }

        protocol_service(protocol);
        if (protocol_wait_for_activity(protocol, 100) < 0) {
            protocol_clear_waiting_ack(protocol, sequence_number);
            return RESULT_ERROR;
        }
        Message incoming;
        Address source;
        Result result = protocol_receive(protocol, &incoming, &source);
        if (result == RESULT_ERROR) {
            protocol_clear_waiting_ack(protocol, sequence_number);
            return result;
        }
    }

    protocol_clear_waiting_ack(protocol, sequence_number);
    return RESULT_TIMEOUT;
}
