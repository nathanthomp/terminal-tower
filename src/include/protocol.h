#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <arpa/inet.h>
#include <pthread.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define MAX_MESSAGE_SIZE 256
#define PROTOCOL_TIMEOUT_SECONDS 5
#define PROTOCOL_MAX_RETRANSMISSIONS 3
#define PROTOCOL_MAX_PENDING 64
#define PROTOCOL_RECENT_MESSAGES 128
#define MESSAGE_FLAG_RELIABLE 0x01

typedef struct sockaddr_in Address;

typedef enum uint8_t {
    MESSAGE_PLAYER_CONNECT = 1,
    MESSAGE_PLAYER_CONNECT_ACK = 2,
    MESSAGE_PLAYER_CONNECTED = 3,

    MESSAGE_PLAYER_DISCONNECT = 4,
    MESSAGE_PLAYER_DISCONNECTED = 5,

    MESSAGE_PLAYER_MOVE = 6,
    MESSAGE_PLAYER_JUMP = 14,

    MESSAGE_GAME_START = 7,
    MESSAGE_GAME_PAUSE = 8,

    MESSAGE_GAME_STATE = 10,

    MESSAGE_PING = 11,
    MESSAGE_PONG = 12,
    MESSAGE_ERROR = 13,
    MESSAGE_ACK = 15,

    MESSAGE_ANY = 127,
} Type;

typedef struct {
    uint8_t type;
    uint16_t session_id;
    uint8_t flags;
    uint16_t sequence_number;
    uint16_t length;
    char content[248];
} Message;

typedef struct {
    bool active;
    bool wait_for_ack;
    bool acknowledged;
    bool failed;
    uint16_t sequence_number;
    uint16_t session_id;
    unsigned int transmissions;
    struct timespec deadline;
    Address destination;
    char packet[MAX_MESSAGE_SIZE];
} ProtocolPending;

typedef struct {
    bool active;
    uint16_t sequence_number;
    uint16_t session_id;
    Address source;
    struct timespec received_at;
} ProtocolReceived;

typedef struct {
    int socket_fd;
    uint16_t next_sequence_number;
    size_t next_received_index;
    bool initialized;
    pthread_mutex_t mutex;
    ProtocolPending pending[PROTOCOL_MAX_PENDING];
    ProtocolReceived received[PROTOCOL_RECENT_MESSAGES];
} Protocol;

typedef enum {
    RESULT_SENT = 2,
    RESULT_MESSAGE = 1,
    RESULT_NOTHING = 0,
    RESULT_ERROR = -1,
    RESULT_TIMEOUT = -2,
    RESULT_DUPLICATE = -3,
} Result;

Message message_init(const Type type, const char *content);

int protocol_init(Protocol *protocol, const int socket_fd);
void protocol_destroy(Protocol *protocol);

Result protocol_send(Protocol *protocol, Message *message, const Address *destination);
Result protocol_send_wait_ack(Protocol *protocol, Message *message, const Address *destination,
                             const int timeout);

Result protocol_receive(Protocol *protocol, Message *message, Address *source);

Result protocol_wait(Protocol *protocol, Message *message, Address *source, const Type type,
                     const int timeout);
#endif