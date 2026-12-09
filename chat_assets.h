#ifndef CHAT_ASSETS_H
#define CHAT_ASSETS_H
#include "bare_files.h"
typedef struct { const char *name; bare_asset asset; } ChatAsset;
extern const ChatAsset chat_assets[];
extern const size_t chat_asset_count;
#endif
