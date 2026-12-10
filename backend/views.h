#ifndef CHAT_VIEWS_H
#define CHAT_VIEWS_H
#include "chat.h"
void view_workspace_icon(Buffer *, Id, Id, const char *);

bool fragment_requested(bare_request *);
bool document_requested(bare_request *);
bare_response *view_error_page(bare_request *, int);
bool profile_link_visible(const Context *, const char *);
bool preference_tab_exists(const char *);
size_t view_count(Json *);
Json *view_row(Json *, size_t);
void view_icon(Buffer *, const char *);
void view_conversation_url(Buffer *, const char *key, const char *kind, Id id, const char *slug);
bare_response *preferences_view(bare_request *);
void view_avatar(Buffer *, Json *, const char *presence);
void view_person_name(Buffer *, Json *, bool display, bool alternate);
void view_button(Buffer *, const char *attribute, const char *action, const char *style,
                 const char *icon, const char *label);
void view_option(Buffer *, const char *value, const char *label, bool selected);
void view_page(Buffer *, const char *title, const char *extra);
void view_size(Buffer *,Id);
void view_browser(Buffer *, const Context *, const char *view, Id target, const char *label);
bare_response *view_members(Context *, Json *, const char *, bool, bool, Id);
bare_response *view_insights(Context *, Json *, const char *, Id days);
bare_response *view_panel(bare_request *);
bare_response *view_channel_directory(bare_request *);
bare_response *view_group_channels(bare_request *);
bare_response *view_dialog(bare_request *);
bare_response *view_sidebar(Context *, Json *state);
bare_response *view_recent_chats(bare_request *);
Json *view_channel(const Context *);
bare_response *view_details(Context *, Json *channel, Json *details);
Json *channel_resource_data(const Context *);
void view_channel_resources(Buffer *,const Context *);
#endif
