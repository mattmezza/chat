#include "relay.h"
#include <string.h>

bare_status relay_seed(const app_state *app)
{
    sqlite3 *db = relay_db(app);
    if (!db || !run_sql(db, "BEGIN IMMEDIATE", "")) {
        sqlite3_close(db);
        return BARE_IO;
    }
    if (number(db, "SELECT count(*) FROM workspaces", "")) {
        sqlite3_close(db);
        return BARE_OK;
    }
    const char *fixture =
        "INSERT INTO users(id,email,name,initials,color) VALUES"
        "(1,'maya@studio.example','Maya Chen','MC','lavender'),"
        "(2,'olivia@studio.example','Olivia Rhye','OR','pink'),"
        "(3,'phoenix@studio.example','Phoenix Baker','PB','peach'),"
        "(4,'lana@studio.example','Lana Steiner','LS','teal'),"
        "(5,'demi@studio.example','Demi Wilkinson','DW','blue'),"
        "(6,'drew@studio.example','Drew Cano','DC','peach');"
        "INSERT INTO organizations VALUES(1,'Studio North');"
        "INSERT INTO workspaces(id,org_id,name,slug) VALUES(1,1,'Studio North','studio-north');"
        "INSERT INTO members(workspace_id,user_id,role,seen) SELECT 1,id,CASE WHEN id=1 THEN 'owner' ELSE "
        "'member' END,unixepoch() FROM users;"
        "INSERT INTO channels(id,workspace_id,name,topic,kind,created_by) VALUES"
        "(1,1,'design-team','Design reviews, works in progress, and everything in between.','public',1),"
        "(2,1,'general','Announcements and conversations for everyone at Studio North.','public',1),"
        "(3,1,'product','Plan, build, and ship products together.','public',1),"
        "(4,1,'engineering','Engineering updates and technical discussions.','public',1),"
        "(5,1,'random','Around the studio and off-topic conversations.','public',1),"
        "(6,1,'1-2','','dm',1),(7,1,'1-3','','dm',1),(8,1,'1-4','','dm',1);"
        "INSERT INTO channel_members VALUES(1,1,1),(1,2,1),(2,1,1),(3,1,1),(4,1,1),(5,1,1),"
        "(6,1,0),(6,2,0),(7,1,0),(7,3,0),(8,1,0),(8,4,0);"
        "INSERT INTO sections(id,workspace_id,user_id,name,position) VALUES(1,1,1,'Favorites',1);"
        "INSERT INTO section_channels VALUES(1,1),(1,3);"
        "INSERT INTO user_groups VALUES(1,1,'design');"
        "INSERT INTO group_members VALUES(1,1),(1,2),(1,3),(1,4);"
        "INSERT INTO messages(id,channel_id,user_id,body,created) VALUES"
        "(1,1,2,'Morning, team! I’ve pulled together the latest explorations for the onboarding flow. Take a "
        "look before our 2 PM review. ✨',unixepoch('now','start of day')+32400),"
        "(2,1,3,'The empty states are looking much better. I especially like how the first step gives people "
        "something to do right away.',unixepoch('now','start of day')+33120),"
        "(3,1,4,'I added a few notes on the mobile layouts. The direction feels good to me. "
        "🙌',unixepoch('now','start of day')+35040),"
        "(4,1,1,'Thanks, everyone! Let’s use the review to settle the first-run experience and leave with a "
        "short list of changes.',unixepoch('now','start of day')+36720),"
        "(5,2,1,'Welcome to Studio North! Share a quick hello here when you get settled.',unixepoch()-7200),"
        "(6,3,5,'The product planning notes are ready for review.',unixepoch()-4400),"
        "(7,4,6,'Build is green. The preview is ready for testing.',unixepoch()-3500),"
        "(8,5,2,'Coffee walk at 3?',unixepoch()-2100),"
        "(9,6,2,'I’ll bring the onboarding sketches to our next review.',unixepoch()-5000),"
        "(10,7,3,'Thanks for taking a look!',unixepoch()-9000),"
        "(11,8,4,'Let me know when you’re free to review the mobile layout.',unixepoch()-2500);"
        "INSERT INTO messages(id,channel_id,user_id,body,thread_id,created) VALUES"
        "(12,1,5,'I’ll add a note about the signup copy before the review.',1,unixepoch('now','start of "
        "day')+32700),"
        "(13,1,2,'Perfect, thank you!',1,unixepoch('now','start of day')+32900);"
        "INSERT INTO reactions "
        "VALUES(1,1,'🔥'),(1,3,'🔥'),(1,4,'🔥'),(1,5,'👍'),(1,2,'👍'),(3,1,'🙌'),(3,2,'🙌');"
        "INSERT INTO channel_reads VALUES(1,1,13),(2,1,5),(3,1,6),(5,1,8),(6,1,9),(7,1,10);"
        "INSERT INTO audit(workspace_id,actor,action,detail) VALUES"
        "(1,1,'workspace.created','Studio "
        "North'),(1,1,'channel.created','design-team'),(1,1,'group.created','design');";
    const char preview[] = "🔭  ONBOARDING EXPLORATIONS\n\n☐ First-run experience\n☐ Mobile empty states\n☐ "
                           "Signup copy\n\nStudio North · Design team\n";
    bool result =
        sqlite3_exec(db, fixture, NULL, NULL, NULL) == SQLITE_OK &&
        run_sql(db, "INSERT INTO files(message_id,user_id,name,mime,size,data) VALUES(1,2,?,'text/plain',?,?)",
                "sib", "Onboarding exploration notes.txt", (Id)(sizeof(preview) - 1),
                ((bare_str){preview, sizeof(preview) - 1})) &&
        run_sql(db, "COMMIT", "");
    if (!result)
        run_sql(db, "ROLLBACK", "");
    sqlite3_close(db);
    return result ? BARE_OK : BARE_IO;
}
