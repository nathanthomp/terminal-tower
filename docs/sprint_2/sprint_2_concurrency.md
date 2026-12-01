# Concurrency

## Server Concurrency Model Selection

- **Concurrency Model**: Multi-Threading.
    - A dedicated thread is created for each client session on the server. Each player session will be responsible for processing incoming messages from the client, making updates to the game state, sending responses back to the client, and making sure the player is still active and connected to the game. The main game loop will run on its own thread, waiting for messages to arrive and passing them onto the appropriate player session thread for processing.
    - The shared memory structures will use mutual-exclusion locks, and a message queue to ensure that the game state is updated in a thread-safe manner. The different connection threads will be responsible for adding messages to a message queue, which will be processed in a FIFO manner by the main game loop thread. This will ensure that all messages are processed in the order they were received, maintaining the integrity of the game state.

## Client State & Turn Synchronization Scheme

```mermaid
sequenceDiagram
    autonumber
    actor Client1 as Player1
    participant Server as Game Server
    actor Client2 as Player2

    Client1->>Server: PLAYER_CONNECT (id: "Player1")
    Server->>Client1: PLAYER_CONNECT_ACK (session: "1234567890")
    Note over Server: Broadcast PLAYER_CONNECTED (id: "Player1")
    Note over Server: Broadcast GAME_WAIT

    Client2->>Server: PLAYER_CONNECT (id: "Player2")
    Note over Server: Broadcast PLAYER_CONNECTED (id: "Player2")
    Note over Server: Broadcast GAME_READY

    Client1->>Server: GAME_START
    Note over Server: Broadcast GAME_STARTED

    Client1->>Server: PLAYER_MOVE (x: 30, y: 0)
    Note over Server: Server validates: Is this a valid location?
    Note over Server: Add move command to game's command queue
    alt Valid
        Note over Server: Process all movements and update game state
        Note over Server: Broadcast updated player positions
        Server-->>Client1: PLAYER_UPDATE (Players)
        Server-->>Client2: PLAYER_UPDATE (Players)
    else Game Over
        Note over Server: Updated player position reslts in a win condition
        Server->>Client1: GAME_END (Game)
        Server->>Client2: GAME_END (Game)
    else Invalid
        Server-->>Client1: ERROR ("Invalid Move")
    end
```

## Score & Leaderboard Synchronization Design

- Game state will be stored in a thread-safe data structure within the server's memory. The server will maintain a score table that keeps track of each player's score and position in the game. When a player makes a move, the server will validate the move and update the game state accordingly. The updated score table will then be broadcast to both connected clients to ensure that they have the latest information about their scores and positions.