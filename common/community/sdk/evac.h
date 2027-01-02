#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// Returns the required buffer size including the UTF-8 terminator, or 0 if
// unavailable. Never writes a partial path. Works without online access.
size_t evac_save_root_v1(const char* save_format,char* path,size_t capacity);
// Call once when the game is ready. Bytes are valid during the call only.
// Return 1 from the callback only if the game accepted the selected replay.
typedef int (*evac_player_fn)(void* context,const void* data,size_t size);
// 0: normal launch, 1: accepted, -1: invalid or rejected request.
int evac_play_replay_v1(const char* game,const char* format,evac_player_fn player,void* context);

// Pass NULL for both endpoint and game to use launcher settings.
// All text is UTF-8. One completion on the calling thread. Copy data before
// returning. Success returns JSON except for download, which returns raw bytes.
// Failure returns a non-zero status and a diagnostic string.
typedef void (*evac_result_fn)(void* context,int status,const void* data,size_t size);
void evac_community_v1(const char* endpoint,const char* game,const char* operation,
                       const char* json,const void* replay,size_t size,
                       evac_result_fn complete,void* context);
#ifdef __cplusplus
}
#endif
