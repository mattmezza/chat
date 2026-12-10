#ifndef APP_EMBEDDED_H
#define APP_EMBEDDED_H
#include "bare_db.h"
#ifdef APP_DATABASE
extern const bare_migration app_migrations[];
extern const size_t app_migration_count;
#endif
#ifdef APP_HTML
#include "bare_files.h"
#include "bare_html.h"
extern const bare_templates app_templates;
extern const bare_str app_css;
extern const bare_asset app_css_asset;
extern const char app_asset_build[];
extern const bare_named_asset app_assets[];
extern const size_t app_asset_count;
#endif
#endif
