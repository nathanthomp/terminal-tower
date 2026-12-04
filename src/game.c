#include "include/game.h"
#include <stdio.h>
#include <string.h>

static int game_surface_y(const int x) {
    int distance = abs(x - GAME_MAP_CENTER_X);
    int rise;
    if (distance >= GAME_MAP_CENTER_X / 2) {
        rise = (GAME_MAP_CENTER_X - distance) / 3;
    } else {
        int upper_slope_distance = GAME_MAP_CENTER_X / 2 - distance;
        rise = 10 + (upper_slope_distance * 19) / (GAME_MAP_CENTER_X / 2);
    }
    return GAME_MAP_HEIGHT - 2 - rise;
}

static bool game_is_solid(const Map *map, const int x, const int y) {
    if (x < 0 || x >= map->width || y >= map->height) {
        return true;
    }
    if (y < 0) {
        return false;
    }
    return map->tiles[y * map->width + x] == '#';
}

static void game_player_set_position(Player *player, const float y) {
    player->vertical_position = y;
    player->y = (int)y;
}

static bool game_check_goal(Game *game, const Player *player) {
    if (player->x == GAME_MAP_CENTER_X && player->y == GAME_GOAL_Y) {
        game->state = STATE_ENDED;
        return true;
    }
    return false;
}

static void game_map_init(Map *map) {
    map->width = GAME_MAP_WIDTH;
    map->height = GAME_MAP_HEIGHT;
    memset(map->tiles, '#', sizeof(map->tiles));
    for (int x = 0; x < GAME_MAP_WIDTH; x++) {
        int surface_y = game_surface_y(x);
        for (int y = 0; y < surface_y; y++) {
            map->tiles[y * GAME_MAP_WIDTH + x] = ' ';
        }
    }
    map->tiles[GAME_GOAL_Y * GAME_MAP_WIDTH + GAME_MAP_CENTER_X] = '*';
}

int game_init(Game *game) {
    game->player_count = 0;
    game->state = STATE_WAITING;
    game_map_init(&game->map);

    return 0;
}

int game_add_player(Game *game, const Player *player) {
    if (game->player_count >= MAX_PLAYERS) {
        return -1;
    }

    bool duplicate_player = false;
    for (size_t i = 0; i < game->player_count; i++) {
        const Player existing_player = game->players[i];
        if (strcmp(existing_player.id, player->id) == 0) {
            duplicate_player = true;
            break;
        }
    }
    if (duplicate_player) {
        return -1;
    }

    Player new_player = *player;
    new_player.x = game->player_count == 0 ? GAME_PLAYER_START_LEFT_X
                                           : GAME_PLAYER_START_RIGHT_X;
    new_player.y = game_surface_y(new_player.x) - 1;
    new_player.vertical_position = (float)new_player.y;
    new_player.vertical_velocity = 0.0f;
    new_player.grounded = true;
    game->players[game->player_count] = new_player;
    game->player_count++;

    return 0;
}

void game_remove_player(Game *game, const Player *player) {
    for (size_t i = 0; i < game->player_count; i++) {
        if (strcmp(game->players[i].id, player->id) == 0) {
            for (size_t j = i + 1; j < game->player_count; j++) {
                game->players[j - 1] = game->players[j];
            }
            game->player_count--;
            game->players[game->player_count] = (Player){0};
            break;
        }
    }
}

bool game_move_player(Game *game, const char *player_id, const int delta_x, const int delta_y) {
    if (game->state != STATE_PLAYING || (delta_x != -1 && delta_x != 1) || delta_y != 0) {
        return false;
    }

    for (size_t i = 0; i < game->player_count; i++) {
        Player *player = &game->players[i];
        if (strcmp(player->id, player_id) != 0) {
            continue;
        }

        int next_x = player->x + delta_x;
        int player_y = (int)player->vertical_position;
        if (game_is_solid(&game->map, next_x, player_y)) {
            return false;
        }

        player->x = next_x;
        player->y = player_y;
        if (player->grounded && !game_is_solid(&game->map, player->x, player->y + 1)) {
            player->grounded = false;
        }
        game_check_goal(game, player);
        return true;
    }

    return false;
}

bool game_jump_player(Game *game, const char *player_id) {
    if (game->state != STATE_PLAYING) {
        return false;
    }

    for (size_t i = 0; i < game->player_count; i++) {
        Player *player = &game->players[i];
        if (strcmp(player->id, player_id) != 0) {
            continue;
        }
        if (!player->grounded || !game_is_solid(&game->map, player->x, player->y + 1)) {
            player->grounded = false;
            return false;
        }
        player->grounded = false;
        player->vertical_velocity = GAME_JUMP_VELOCITY;
        return true;
    }
    return false;
}

bool game_update_physics(Game *game, const float delta_time) {
    if (game->state != STATE_PLAYING || delta_time <= 0.0f) {
        return false;
    }

    bool changed = false;
    for (size_t i = 0; i < game->player_count; i++) {
        Player *player = &game->players[i];
        int old_y = player->y;

        if (player->grounded && !game_is_solid(&game->map, player->x, player->y + 1)) {
            player->grounded = false;
        }

        if (!player->grounded) {
            player->vertical_velocity += GAME_GRAVITY * delta_time;
            float next_position =
                player->vertical_position + player->vertical_velocity * delta_time;
            int surface_y = game_surface_y(player->x);
            float ground_position = (float)(surface_y - 1);

            if (player->vertical_velocity >= 0.0f && next_position >= ground_position) {
                game_player_set_position(player, ground_position);
                player->vertical_velocity = 0.0f;
                player->grounded = true;
            } else if (next_position < 0.0f) {
                game_player_set_position(player, 0.0f);
                player->vertical_velocity = 0.0f;
            } else if (game_is_solid(&game->map, player->x, (int)next_position)) {
                game_player_set_position(player, ground_position);
                player->vertical_velocity = 0.0f;
                player->grounded = true;
            } else {
                game_player_set_position(player, next_position);
            }
        }

        if (game_check_goal(game, player) || player->y != old_y) {
            changed = true;
        }
        if (game->state != STATE_PLAYING) {
            break;
        }
    }
    return changed;
}

void game_serialize(const Game *game, char *buffer) {
    memset(buffer, 0, 128);
    buffer[0] = (char)game->state;
    buffer[1] = (char)(unsigned char)game->player_count;

    for (size_t i = 0; i < game->player_count; i++) {
        const Player *player = &game->players[i];
        strncpy(buffer + 2 + (i * 34), player->id, MAX_PLAYER_ID_LENGTH - 1);
        buffer[2 + (i * 34) + MAX_PLAYER_ID_LENGTH - 1] = '\0';
        buffer[2 + (i * 34) + MAX_PLAYER_ID_LENGTH] = (char)player->x;
        buffer[2 + (i * 34) + MAX_PLAYER_ID_LENGTH + 1] = (char)player->y;
    }
}

bool game_deserialize(Game *game, const char *buffer) {
    memset(game, 0, sizeof(*game));
    unsigned char state = (unsigned char)buffer[0];
    unsigned char player_count = (unsigned char)buffer[1];
    if (state > STATE_ENDED || player_count > MAX_PLAYERS) {
        return false;
    }

    game->state = (State)state;
    game->player_count = player_count;
    game_map_init(&game->map);

    for (size_t i = 0; i < game->player_count; i++) {
        Player *player = &game->players[i];
        strncpy(player->id, buffer + 2 + (i * 34), MAX_PLAYER_ID_LENGTH - 1);
        player->id[MAX_PLAYER_ID_LENGTH - 1] = '\0';
        player->x = (unsigned char)buffer[2 + (i * 34) + MAX_PLAYER_ID_LENGTH];
        player->y = (unsigned char)buffer[2 + (i * 34) + MAX_PLAYER_ID_LENGTH + 1];
        if (player->x >= GAME_MAP_WIDTH || player->y >= GAME_MAP_HEIGHT) {
            memset(game, 0, sizeof(*game));
            return false;
        }
        player->vertical_position = (float)player->y;
        player->grounded = game_is_solid(&game->map, player->x, player->y + 1);
    }
    return true;
}

void game_reset(Game *game) {
    game->state = STATE_WAITING;
    for (size_t i = 0; i < game->player_count; i++) {
        game->players[i].x =
            i == 0 ? GAME_PLAYER_START_LEFT_X : GAME_PLAYER_START_RIGHT_X;
        game->players[i].y = game_surface_y(game->players[i].x) - 1;
        game->players[i].vertical_position = (float)game->players[i].y;
        game->players[i].vertical_velocity = 0.0f;
        game->players[i].grounded = true;
    }
}