# Game Finite State Machine

The server is authoritative for the game state and player positions. The map is 129 columns by 32
rows. Coordinates are zero-based, with `x` increasing to the right and `y=0` at the top. Players
start at opposite ends of the mountain's bottom surface: `(0, 29)` and `(128, 29)`.

## States and Transitions

| State | Meaning |
|---|---|
| `WAITING` | Fewer than two players are connected; the server accepts players. |
| `READY` | Two players are connected; either player can press Enter to start. |
| `PLAYING` | The server processes movement, jumping, gravity, and collisions. |
| `PAUSED` | A player disconnected during active play; only that player's ID may reconnect. |
| `ENDED` | A player reached the marked summit goal, or the reconnect deadline expired. |

```mermaid
stateDiagram-v2
    [*] --> WAITING
    WAITING --> READY: Two players connected
    READY --> PLAYING: Either player presses Enter
    READY --> WAITING: Player disconnects
    PLAYING --> PAUSED: A player disconnects
    PAUSED --> PLAYING: Player reconnects within deadline
    PAUSED --> ENDED: Reconnect deadline expires
    PLAYING --> ENDED: Player reaches summit goal
    ENDED --> WAITING: Enter pressed
```

## Disconnect and Reconnect

- An explicit `PLAYER_DISCONNECT` or a missed heartbeat marks a session disconnected. A missed
  heartbeat is detected after 15 seconds without activity.
- If the game was `PLAYING`, the server changes it to `PAUSED` and starts a 30-second reconnect
  deadline when the disconnect is detected.
- During that window, a `PLAYER_CONNECT` request must use the exact same player ID. The server
  restores that player's existing slot and position, updates the session address, and resumes
  `PLAYING`. A different ID cannot take the reserved slot.
- If the deadline expires, the server removes the disconnected player and changes the game to
  `ENDED`. A reconnect after that deadline is not accepted as a resume.
- A disconnect in `WAITING` or `READY` removes the player immediately; `READY` returns to
  `WAITING` and does not start a reconnect timer.

## Movement and Winning

- The client sends left/right movement and jump requests only in `PLAYING`; the server validates
  and applies each request before broadcasting the updated game state.
- Horizontal movement is one tile per keypress. Space requests a jump, accepted only while
  grounded. Players can steer horizontally while airborne.
- The server simulates gravity and terrain collisions at 30 ticks per second. The initial jump
  profile uses a 12-tile/second upward impulse and 24 tiles/second squared gravity, for an
  approximately 3-tile jump. These values can be tuned after playtesting.
- Players pass through each other. Movement and collisions are bounded by the map and its solid
  terrain.
- The first player to occupy the marked summit tile at `(64, 0)` wins.
- Either connected player can press Enter in `ENDED` to reset. Players remain in the game and
  return to their original opposite-end spawns; the game becomes `READY` when two remain or
  `WAITING` otherwise.

## Map Rendering

- The map is a 32-row by 129-column character array. Solid rock forms a symmetric mountain with
  gentle lower slopes and steeper upper slopes, meeting at the narrow center summit. The goal at
  `(64, 0)` is marked with `*`.
- Clients show the map and server-broadcast player positions only in `PLAYING`. In `WAITING`,
  `READY`, `PAUSED`, and `ENDED`, the client centers a concise status message and hides the map and
  players.
- On terminals narrower or shorter than the map, the gameplay viewport is centered on the local
  player's position and clipped to the terminal body.
