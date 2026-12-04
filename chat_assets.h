#ifndef CHAT_ASSETS_H
#define CHAT_ASSETS_H
#include "bare.h"
typedef struct { const char *name, *mime; bare_str data; } ChatAsset;
extern const ChatAsset chat_assets[];
extern const size_t chat_asset_count;
#endif
