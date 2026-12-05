# Concurrency and Game Behavior Design

This game will use a multi-threaded concurrency model on the server to handle multiple client connections and game state updates. Each client will have its own dedicated thread on the server, allowing for simultaneous processing of messages and game state updates. The server will maintain a shared game state that is updated in a thread-safe manner using mutual-exclusion locks and message queues.

## Server Concurrency Model Selection

- **Concurrency Model**: Multi-Threading.
    - A dedicated thread is created for each client session on the server. Each player session will be responsible for processing incoming messages from the client, making updates to the game state, sending responses back to the client, and making sure the player is still active and connected to the game. The main game loop will run on its own thread, waiting for messages to arrive and passing them onto the appropriate player session thread for processing.
    - The shared memory structures will use mutual-exclusion locks, and a message queue to ensure that the game state is updated in a thread-safe manner. The different connection threads will be responsible for adding messages to a message queue, which will be processed in a FIFO manner by the main game loop thread. This will ensure that all messages are processed in the order they were received, maintaining the integrity of the game state.

## Client State & Turn Synchronization Scheme

When a client connects to the server, it will establish a session on the server and receive a session ID. Once there are two clients connected, either player can send a game start message which will initiate the game.

```mermaid
sequenceDiagram
    actor Client1 as Player1
    participant Server as Game Server
    actor Client2 as Player2

    Client1->>Server: PLAYER_CONNECT
    Server-->>Client1: PLAYER_CONNECT_ACK
    Server-->>Client1: PLAYER_CONNECTED       
    Server-->>Client1: GAME_STATE

    Client2->>Server: PLAYER_CONNECT
    Server-->>Client2: PLAYER_CONNECT_ACK
    par
        Server-->>Client1: PLAYER_CONNECTED
    and
        Server-->>Client2: PLAYER_CONNECTED
    end
    Server-->>Client2: GAME_STATE

    alt Player 1 Starts Game
        Client1->>Server: GAME_START
    else Player 2 Starts Game
        Client2->>Server: GAME_START
    end

    par
        Server-->>Client1: GAME_STATE
    and
        Server-->>Client2: GAME_STATE
    end
```

Once the game has started, the server will maintain the game state and broadcast updates to both clients. Each client will be responsible for rendering the game state on their own terminal, and sending updates to the server about their actions.

Since this game is real-time and does not have traditional turns, the game will be designed to allow both players to move simultaneously and the server will validate each player's actions and update the game state accordingly. The server will broadcast the updated game state to both clients after each update, ensuring that both clients are synchronized with the latest game state.

```mermaid
sequenceDiagram
    actor Client1 as Player1
    participant Server as Game Server
    actor Client2 as Player2

    Client1->>Server: PLAYER_MOVE
    alt Valid Move
        par
            Server-->>Client1: GAME_STATE
        and
            Server-->>Client2: GAME_STATE
        end
    end

    Client2->>Server: PLAYER_MOVE
    alt Valid Move
        par
            Server-->>Client1: GAME_STATE
        and
            Server-->>Client2: GAME_STATE
        end
    end
```

## Score & Leaderboard Synchronization Design

- Game state will be stored in a thread-safe data structure within the server's memory. The server will maintain a score table that keeps track of each player's score and position in the game. When a player makes a move, the server will validate the move and update the game state accordingly. The updated score table will then be broadcast to both connected clients to ensure that they have the latest information about their scores and positions.