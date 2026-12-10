#ifndef CHAT_SLACK_PAYLOAD_H
#define CHAT_SLACK_PAYLOAD_H

#include "chat.h"

Json *slack_input(bare_request *);
void slack_text(Buffer *, const char *);
void slack_visible_blocks(Buffer *, Json *);
bool slack_persist_payload(sqlite3 *, Id, Json *, const char *);

#endif
