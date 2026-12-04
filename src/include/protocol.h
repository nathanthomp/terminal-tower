#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <arpa/inet.h>
#include <stdint.h>

#define MAX_MESSAGE_SIZE 256
#define PROTOCOL_TIMEOUT_SECONDS 5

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

typedef enum {
    RESULT_SENT = 2,
    RESULT_MESSAGE = 1,
    RESULT_NOTHING = 0,
    RESULT_ERROR = -1,
    RESULT_TIMEOUT = -2,
} Result;

Message message_init(const Type type, const char *content);

Result protocol_send(const int socket_fd, const Message *message, const Address *destination);

Result protocol_receive(const int socket_fd, Message *message, Address *source);

Result protocol_wait(const int socket_fd, Message *message, Address *source, const Type type,
                     const int timeout);
#endif