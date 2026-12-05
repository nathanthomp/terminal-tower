# Protocol Specification

This game uses a custom protocol built on UDP. The `MESSAGE_FLAG_RELIABLE` bit in the message header opts a message into acknowledgements, retransmission, and duplicate suppression. Messages without the bit are sent once, without an acknowledgement.


## Transport Layer & Packet Framing Mechanism

- **Unreliable transport**: Movement, jump requests, and periodic gameplay snapshots are sent once. A lost snapshot is superseded by a later snapshot.
- **Reliable transport**: A reliable message is sent immediately, then retransmitted after each 5-second interval without an acknowledgement, up to 3 retransmissions (4 total transmissions). The receiver sends a `MESSAGE_ACK` with the original session ID and sequence number in its header. Retransmissions use the same serialized message and sequence number.
- **Duplicate suppression**: The receiver acknowledges every copy of a reliable message, but delivers only its first copy to the application. This prevents a retransmitted action from being applied more than once. The receiver tracks recently handled messages by source address, session ID, and sequence number.
- **Failure handling**: If no acknowledgement arrives after the initial send and all 3 retries, the send/wait operation reports a timeout. This is best-effort reliability over UDP, not a guarantee of delivery.

The reliable flag is bit 0 (`0x01`); other flag bits are currently unused. ACK messages are not themselves reliable and are not acknowledged. Sequence numbers are per protocol context and wrap as 16-bit values.

```mermaid
sequenceDiagram
    autonumber
    participant Sender as Sender
    participant Receiver as Receiver

    Sender->>Receiver: Reliable Message (Sequence Number 1)
    activate Sender
    note over Receiver: Dropped Number 1
    Sender->>Receiver: Reliable Message (Sequence Number 1)
    Receiver-->>Sender: ACK (acknowledged sequence 1)
    deactivate Sender

    Sender->>Receiver: Reliable Message (Sequence Number 3)
    activate Sender
    note over Sender: ACK is dropped
    Sender->>Receiver: Reliable Message (Sequence Number 3)
    note over Receiver: Duplicate is not delivered again
    Receiver-->>Sender: ACK (acknowledged sequence 3)
    deactivate Sender
```

- **Serialization and Header Format**: The wire packet is a fixed 256-byte datagram with an 8-byte header and up to 248 bytes of content. Header integer fields are big-endian. The length field is the meaningful content length; unused content bytes are padding. The header contains:
    - Byte[0] **Type**: Type of the message, indicated by a predefined set of message types.
    - Byte [1-2] **Session ID**: Unique identifier for the player session, used for authentication and tracking.
    - Byte [3] **Flags**: Bit 0 indicates reliable delivery when set.
    - Byte [4-5] **Sequence Number**: Identifies this message for acknowledgements and duplicate suppression; it does not guarantee application-level ordering.
    - Byte [6-7] **Length**: Number of meaningful content bytes.
    - Byte [8-255] **Content**: The actual content of the message, up to 248 bytes.

```mermaid
packet
    0-7: "Type"
    8-23: "Session ID"
    24-31: "Flags"
    32-47: "Sequence Number"
    48-63: "Length"
    64-95: "Data (Variable Length)"
```

## Application Message Types

| Message Type | Transport Protocol | Direction | Method | Description |
|--------------|--------------------|-----------|--------|-------------|
| PLAYER_CONNECT      | Custom (UDP) | Client -> Server | | Reliable; player requests connection to game server |
| PLAYER_CONNECT_ACK  | Custom (UDP) | Server -> Client | UNICAST | Reliable; response to connection request, returns session ID |
| PLAYER_CONNECTED    | Custom (UDP) | Server -> Client | BROADCAST | Reliable; connection notification |
| PLAYER_DISCONNECT   | Custom (UDP) | Client -> Server | | Reliable; player requests disconnect |
| PLAYER_DISCONNECTED | Custom (UDP) | Server -> Client | BROADCAST | Reliable; disconnection notification |
| GAME_STATE          | Custom (UDP) | Server -> Client | BROADCAST | Initial and state-transition snapshots are reliable; periodic gameplay snapshots are unreliable |
| GAME_START          | Custom (UDP) | Client -> Server | | Reliable; start/reset request |
| GAME_PAUSE          | Custom (UDP) | Client -> Server | | Not currently used |
| PLAYER_MOVE         | Custom (UDP) | Client -> Server | | Unreliable; update player position |
| PLAYER_JUMP         | Custom (UDP) | Client -> Server | | Unreliable; request a jump while grounded |
| PING                | Custom (UDP) | Server -> Client | UNICAST | Unreliable; ping message for activity and latency check |
| PONG                | Custom (UDP) | Client -> Server | | Unreliable; pong response |
| ERROR               | Custom (UDP) | Server -> Client | UNICAST | Reliable connection error |
| ACK                 | Custom (UDP) | Both directions | UNICAST | Transport ACK; header sequence number identifies the acknowledged message |

## Connection Termination & Socket Lifecycle Management

- **Connection Management**: The protocol will implement a simple connection management system, via sessions, to handle player connections and disconnections. When a player connects, the server will assign them a unique session ID, sending it to the client and maintaining it in their state in memory for authentication purposes. When a player disconnects, the server will clean up their session and notify the other player of the disconnection. The server will also implement a heartbeat mechanism to detect if a player has disconnected unexpectedly, and will clean up their session accordingly.
- **Graceful Termination**: In a graceful, where a client wishes to disconnect, the client sends a `PLAYER_DISCONNECT` message to the server. This can be done when the player has finished playing or wants to leave the game. The server will then respond with a `PLAYER_DISCONNECTED` message, confirming that the player has been removed from the game and any associated resources have been cleaned up.
- **Abnormal Termination**: If a client disconnects unexpectedly, due to network failure, link failure, or a system crash, the server will be able to detect these events with timeout mechanisms implemented via heartbeats.
