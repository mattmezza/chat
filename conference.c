#include "chat.h"
#include <stdio.h>
#include <openssl/hmac.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static bool hex_id(const char *s) { return strlen(s) == 32 && strspn(s, "0123456789abcdef") == 32; }

static Id peer_user(sqlite3 *db, const char *room, const char *peer)
{
    return number(db,
                  "SELECT user_id FROM participants WHERE room_id=? AND peer=? AND left_at IS NULL AND "
                  "heartbeat>unixepoch()-35",
                  "ss", room, peer);
}

static void ice_config(Json *out, Id actor)
{
    Json *ice = json_object_new_array();
    const char *stun = getenv("CHAT_STUN"), *turn = getenv("CHAT_TURN"),
               *username = getenv("CHAT_TURN_USER"), *password = getenv("CHAT_TURN_PASSWORD");
    if (!stun || !*stun)
        stun = "stun:stun.l.google.com:19302";
    if (strcmp(stun, "off")) {
        Json *st = json_object_new_object();
        add_text(st, "urls", stun);
        json_object_array_add(ice, st);
    }
    const char *secret = getenv("CHAT_TURN_SECRET");
    char ephemeral_user[80], ephemeral_password[80];
    if (secret && *secret) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned length;
        snprintf(ephemeral_user, sizeof(ephemeral_user), "%lld:chat-%lld", (Id)time(NULL) + 3600, actor);
        if (HMAC(EVP_sha1(), secret, (int)strlen(secret), (const unsigned char *)ephemeral_user,
                 strlen(ephemeral_user), digest, &length) &&
            EVP_EncodeBlock((unsigned char *)ephemeral_password, digest, (int)length) > 0) {
            username = ephemeral_user;
            password = ephemeral_password;
        }
    }
    if (turn && *turn && username && password) {
        Json *server = json_object_new_object();
        add_text(server, "urls", turn);
        add_text(server, "username", username);
        add_text(server, "credential", password);
        json_object_array_add(ice, server);
    }
    add(out, "ice", ice);
}

bare_response *room_action(bare_request *r)
{
    const char *action = param(r, "action");
    bool polling = !strcmp(action, "poll");
    Context c;
    if (!context_open(&c, r, !polling) || !c.channel)
        return problem(r, 404, "Meeting unavailable.");
    if (!channel_joined(c.db,c.channel,c.actor->id)) {
        sqlite3_close(c.db);
        return problem(r,403,"Join this channel to participate in a meeting.");
    }
    if ((!strcmp(action, "start") || !strcmp(action, "join")) &&
        number(c.db, "SELECT archived FROM channels WHERE id=?", "i", c.channel)) {
        sqlite3_close(c.db);
        return problem(r, 409, "This channel is archived.");
    }
    Json *p = polling ? NULL : read_json(bare_request_body(r));
    const char *room = polling ? query(r, "room") : str(p, "room"),
               *peer = polling ? query(r, "peer") : str(p, "peer");
    Id ch = c.channel, user = c.actor->id;
    Json *out = json_object_new_object();
    bool success = false;
    int status = 422;
    if (hex_id(peer) && (!strcmp(action, "start") || !strcmp(action, "join"))) {
        char active[33] = {0};
        sqlite3_stmt *row =
            sql(c.db, "SELECT id,mode FROM rooms WHERE channel_id=? AND ended IS NULL", "i", ch);
        const char *requested = !strcmp(str(p, "mode"), "voice") ? "voice" : "video";
        char mode[8];
        snprintf(mode, sizeof(mode), "%s", requested);
        if (row && sqlite3_step(row) == SQLITE_ROW) {
            snprintf(active, sizeof(active), "%s", col(row, 0));
            snprintf(mode, sizeof(mode), "%s", col(row, 1));
        }
        sqlite3_finalize(row);
        bool should_start = !strcmp(action, "start") && !*active;
        bool ok_room = should_start
                           ? random_hex(active, 16) &&
                                 run_sql(c.db, "INSERT INTO rooms(id,channel_id,host,mode) VALUES(?,?,?,?)",
                                         "siis", active, ch, user, mode)
                           : *active && (!*room || !strcmp(active, room));
        if (ok_room &&
            number(c.db,
                   "SELECT count(*) FROM participants WHERE room_id=? AND left_at IS NULL AND "
                   "heartbeat>unixepoch()-35",
                   "s", active) < 12 &&
            run_sql(c.db,
                    "INSERT INTO participants(room_id,peer,user_id) VALUES(?,?,?) "
                    "ON CONFLICT(room_id,peer) DO UPDATE SET heartbeat=unixepoch(),left_at=NULL WHERE "
                    "user_id=excluded.user_id",
                    "ssi", active, peer, user) &&
            sqlite3_changes(c.db)) {
            add_text(out, "room", active);
            add_text(out, "mode", mode);
            add_int(out, "host", number(c.db, "SELECT host FROM rooms WHERE id=?", "s", active));
            add_int(out, "cursor",
                    number(c.db, "SELECT coalesce(max(id),0) FROM signals WHERE room_id=?", "s", active));
            ice_config(out, user);
            if (should_start)
                audit(c.db, c.workspace, user, "meeting.started", mode);
            success = true;
        } else
            status = 409;
    } else if (hex_id(room) && hex_id(peer) &&
               number(c.db, "SELECT 1 FROM rooms WHERE id=? AND channel_id=?", "si", room, ch) &&
               peer_user(c.db, room, peer) == user) {
        bool live = number(c.db, "SELECT 1 FROM rooms WHERE id=? AND ended IS NULL", "s", room) > 0;
        if (polling) {
            if (live)
                run_sql(c.db,
                        "UPDATE participants SET heartbeat=unixepoch() WHERE room_id=? AND peer=? AND "
                        "heartbeat<unixepoch()-5",
                        "ss", room, peer);
            add(out, "peers",
                rows(c.db,
                     "SELECT p.peer,p.user_id," CHAT_USER_NAME("u","?3") " name,u.initials,u.color FROM participants p JOIN users u ON "
                     "u.id=p.user_id "
                     "WHERE p.room_id=?1 AND p.peer<>?2 AND p.left_at IS NULL AND p.heartbeat>unixepoch()-35 "
                     "ORDER BY p.joined,p.peer",
                     "ssi",room,peer,(Id)prefers_display_names(&c)));
            add(out, "signals",
                rows(c.db,
                     "SELECT id,sender,kind,payload FROM signals WHERE room_id=? AND id>? "
                     "AND (target=? OR target='*') AND sender<>? ORDER BY id LIMIT 500",
                     "siss", room, integer(query(r, "after")), peer, peer));
            add_int(out, "active", live);
            success = true;
        } else if (live && !strcmp(action, "signal")) {
            const char *kind = str(p, "kind"), *target = str(p, "target");
            Json *data = item(p, "payload");
            const char *encoded = json_object_to_json_string_ext(data, JSON_C_TO_STRING_PLAIN);
            bool direct = !strcmp(kind, "description") || !strcmp(kind, "candidate");
            bool group = !strcmp(kind, "stroke") || !strcmp(kind, "clear") || !strcmp(kind, "recording") ||
                         !strcmp(kind, "screen") || !strcmp(kind, "media");
            if (data && encoded && strlen(encoded) <= 60000 &&
                ((direct && hex_id(target) && peer_user(c.db, room, target)) ||
                 (group && !strcmp(target, "*")))) {
                if (number(
                        c.db,
                        "SELECT count(*) FROM signals WHERE room_id=? AND sender=? AND created>=unixepoch()-2",
                        "ss", room, peer) < 150)
                    success = run_sql(
                        c.db, "INSERT INTO signals(room_id,sender,target,kind,payload) VALUES(?,?,?,?,?)",
                        "sssss", room, peer, target, kind, encoded);
                else
                    status = 429;
            }
        } else if (!strcmp(action, "leave") || !strcmp(action, "end")) {
            bool end = !strcmp(action, "end");
            Id host = number(c.db, "SELECT host FROM rooms WHERE id=?", "s", room);
            if (end && host != user && !channel_manage(&c))
                status = 403;
            else {
                success =
                    run_sql(c.db, "UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND peer=?",
                            "ss", room, peer);
                if (success && (end || !number(c.db,
                                               "SELECT 1 FROM participants WHERE room_id=? AND left_at IS NULL "
                                               "AND heartbeat>unixepoch()-35 LIMIT 1",
                                               "s", room))) {
                    success = run_sql(c.db, "UPDATE rooms SET ended=unixepoch() WHERE id=? AND ended IS NULL",
                                      "s", room);
                    if (success && sqlite3_changes(c.db))
                        audit(c.db, c.workspace, user, "meeting.ended", "");
                }
            }
        }
    } else
        status = 404;
    json_object_put(p);
    if (!polling)
        success = success && run_sql(c.db, "COMMIT", "");
    sqlite3_close(c.db);
    if (!success) {
        json_object_put(out);
        return problem(r, status,
                       status == 409   ? "The meeting is full or has just ended."
                       : status == 403 ? "Only the host or a channel manager can end this meeting for everyone."
                                       : "The meeting action could not be completed.");
    }
    return reply(r, out, 200);
}
