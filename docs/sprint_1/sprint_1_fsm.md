# Game Finite State Machine (FSM) Design

```mermaid
stateDiagram-v2
    [*] -->  GAME_WAIT: Startup and Initialization
    GAME_WAIT --> GAME_START : Players Connected
    GAME_START --> PLAYER_MOVE : Initalize Game
    PLAYER_MOVE --> PLAYER_UPDATE : Determine Win Condition
    PLAYER_UPDATE --> PLAYER_MOVE : Update Player Positions
    PLAYER_UPDATE -->  GAME_END : Victory or Time Limit Reached
    GAME_END --> CLEANUP : Game End and Score Reporting
    CLEANUP --> GAME_WAIT : Reset for Next Game
```