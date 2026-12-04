#ifndef RELAY_ASSETS_H
#define RELAY_ASSETS_H
#include "bare.h"
typedef struct { const char *name, *mime; bare_str data; } RelayAsset;
extern const RelayAsset relay_assets[];
extern const size_t relay_asset_count;
#endif
