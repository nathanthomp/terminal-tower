Corrects dropped packets through retransmission. Retransmission is triggered by a timeout, when a packet sent is lost, or by 

# Protocol Specification

## Transport Layer & Packet Framing Mechanism

- **Transport Protocol**: This game uses a custom protocol built on top of UDP that can provide reliable or unreliable delivery of game messages. The main determination of whether a message will need to be delivered reliably or unreliably will be explicity stated in a flag in the message header. Reliable messages will be sent over UDP with a custom acknowledgment and retransmission mechanism, while unreliable messages will be sent over UDP without any acknowledgment or retransmission.
    - **Reliable Delivery**: For messages that require reliable delivery, the protocol will implement a simple acknowledgment system to ensure that important messages are received by the client. If a message is not acknowledged within a certain time frame, it will be retransmitted until it is successfully received or a maximum number of retries is reached.
    - **Unreliable Delivery**: For messages that do not require reliable delivery, the protocol will send them without any acknowledgment or retransmission. This allows for faster communication of non-critical game updates like player movements and position updates.
    - **Reasoning**: This choice primarity stems from the curiosity of implementing a custom protocol on top of UDP. The goal is to learn how to implement a reliable protocol on top of an unreliable transport layer, like how we learned throught the rdp protocol and the implementation of QUIC (HTTP/3), but also to gain experience with the challenges and trade-offs involved in doing so.
- **Serialization Format**: Binary encoding with a bit order of big-endian, implemented by a byte buffer.
- **Framing Rule**: Length-Prefixed Framing with the following headers:
    - **Type**: Type of the message, indicated by a predefined set of message types.
    - **Length**: Determines the size and bounds of the message data.


## Application Message Types

| Message Type | Transport Protocol | Direction | Method | Description |
|--------------|--------------------|-----------|--------|-------------|
| PLAYER_CONNECT      | Custom (UDP) | Client -> Server | | Player requests connection to game server |
| PLAYER_CONNECT_ACK  | Custom (UDP) | Server -> Client | UNICAST | Acknowledgment of player connection request, returns session ID |
| PLAYER_CONNECTED    | Custom (UDP) | Server -> Client | BROADCAST | Acknowledgment of player connection to all sessions |
| PLAYER_DISCONNECT   | Custom (UDP) | Client -> Server | | Player requests disconnects from game server |
| PLAYER_DISCONNECTED | Custom (UDP) | Server -> Client | BROADCAST | Acknowledgment of player disconnection to all sessions |
| GAME_STATE          | Custom (UDP) | Server -> Client | BROADCAST | Transfer of all game state |
| GAME_START          | Custom (UDP) | Client -> Server | | Player starts the game |
| GAME_PAUSE          | Custom (UDP) | Client -> Server | | Game is paused |
| PLAYER_MOVE         | Custom (UDP) | Client -> Server | | Update player position |
| PING                | Custom (UDP) | Server -> Client | UNICAST | Ping message for activity and latency check |
| PONG                | Custom (UDP) | Client -> Server | | Pong message for activity and latency check |
| ERROR               | Custom (UDP) | Server -> Client | UNICAST | Error message |

## Connection Termination & Socket Lifecycle Management

- **Connection Management**: The protocol will implement a simple connection management system, via sessions, to handle player connections and disconnections. When a player connects, the server will assign them a unique session ID and maintain their state in memory for authentication purposes. When a player disconnects, the server will clean up their session and notify the other player of the disconnection. The server will also implement a heartbeat mechanism to detect if a player has disconnected unexpectedly, and will clean up their session accordingly.
- **Graceful Termination**: In a graceful, where a client wishes to disconnect, the client sends a `PLAYER_DISCONNECT` message to the server. This can be done when the player has finished playing or wants to leave the game. The server will then respond with a `PLAYER_DISCONNECTED` message, confirming that the player has been removed from the game and any associated resources have been cleaned up.
- **Abnormal Termination**: If a client disconnects unexpectedly, due to network failure, link failure, or a system crash, the server will be able to detect these events with timeout mechanisms implemented via heartbeats.