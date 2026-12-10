#include "chat.h"
#include "contracts.gen.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <stdio.h>
#include <string.h>

static bool bookmark_parent(const Context *c,Id id)
{
    return id==0 || number(c->db,"SELECT 1 FROM channel_bookmarks WHERE channel_id=? AND id=? AND kind='folder'",
        "ii",c->channel,id);
}

static bool move_bookmark(const Context *c,Id id,Id folder,Id before,Id direction)
{
    Json *source=rows(c->db,"SELECT kind,coalesce(parent_id,0) parent,position FROM channel_bookmarks WHERE channel_id=? AND id=?",
        "ii",c->channel,id);
    Json *row=json_object_array_get_idx(source,0);
    bool valid=row && bookmark_parent(c,folder) && (!folder || !strcmp(str(row,"kind"),"link"));
    if (valid && direction) {
        Id current=val(row,"position"), parent=val(row,"parent");
        const char *statement=direction<0 ?
            "SELECT id,position FROM channel_bookmarks WHERE channel_id=? AND parent_id IS nullif(?,0) AND position<? ORDER BY position DESC LIMIT 1" :
            "SELECT id,position FROM channel_bookmarks WHERE channel_id=? AND parent_id IS nullif(?,0) AND position>? ORDER BY position LIMIT 1";
        Json *neighbors=rows(c->db,statement,"iii",c->channel,parent,current);
        Json *other=json_object_array_get_idx(neighbors,0);
        valid=!other || run_sql(c->db,"UPDATE channel_bookmarks SET position=CASE id WHEN ? THEN ? ELSE ? END "
            "WHERE id IN (?,?)","iiiii",id,val(other,"position"),current,id,val(other,"id"));
        json_object_put(neighbors);
    } else if (valid && before!=id) {
        Id position=before ? number(c->db,"SELECT position FROM channel_bookmarks WHERE channel_id=? "
            "AND parent_id IS nullif(?,0) AND id=?","iii",c->channel,folder,before) :
            number(c->db,"SELECT coalesce(max(position),0)+1 FROM channel_bookmarks WHERE channel_id=? "
                "AND parent_id IS nullif(?,0)","ii",c->channel,folder);
        valid=position>0 &&
            (!before || run_sql(c->db,"UPDATE channel_bookmarks SET position=position+1 WHERE channel_id=? "
                "AND parent_id IS nullif(?,0) AND position>=?","iii",c->channel,folder,position)) &&
            run_sql(c->db,"UPDATE channel_bookmarks SET parent_id=nullif(?,0),position=? WHERE id=?","iii",folder,position,id);
    }
    json_object_put(source);
    return valid;
}

static bool save_bookmark(const Context *c,const bookmark_input *p)
{
    Id id=p->id, folder=p->parent;
    const char *action=request_string(c->req,p->action), *kind=request_string(c->req,p->kind),
               *title=request_string(c->req,p->title), *url=request_string(c->req,p->url);
    if (!strcmp(action,"move")) return move_bookmark(c,id,folder,p->before,p->direction);
    if (!strcmp(action,"delete")) {
        Id next=number(c->db,"SELECT coalesce(max(position),0)+1 FROM channel_bookmarks WHERE channel_id=? "
            "AND parent_id IS NULL","i",c->channel);
        return run_sql(c->db,"UPDATE channel_bookmarks SET position=position+?,parent_id=NULL "
            "WHERE channel_id=? AND parent_id=?","iii",next,c->channel,id) &&
            run_sql(c->db,"DELETE FROM channel_bookmarks WHERE channel_id=? AND id=?","ii",c->channel,id);
    }
    bool link=!strcmp(kind,"link");
    if (strcmp(action,"save") || (link ? !public_url(url) : strcmp(kind,"folder") || !name_ok(title,160)) ||
        strlen(title)>160 || strpbrk(title,"\r\n") || !bookmark_parent(c,folder) || (!link && folder)) return false;
    Id link_id=link ? register_link(c->db,url) : 0;
    if (link && !link_id) return false;
    if (!id)
        return run_sql(c->db,"INSERT INTO channel_bookmarks(channel_id,kind,title,link_id,parent_id,position) "
            "SELECT ?1,?2,?3,nullif(?4,0),nullif(?5,0),coalesce(max(position),0)+1 FROM channel_bookmarks "
            "WHERE channel_id=?1 AND parent_id IS nullif(?5,0)","issii",c->channel,kind,title,link_id,folder);
    if (!run_sql(c->db,"UPDATE channel_bookmarks SET title=?,link_id=nullif(?,0) WHERE channel_id=? AND id=? AND kind=?",
            "siiis",title,link_id,c->channel,id,kind) || !sqlite3_changes(c->db)) return false;
    return number(c->db,"SELECT coalesce(parent_id,0) FROM channel_bookmarks WHERE id=?","i",id)==folder ||
        move_bookmark(c,id,folder,0,0);
}

#ifdef APP_HTML
static Json *bookmark_list(const Context *c)
{
    return rows(c->db,"SELECT b.id,b.kind,b.link_id,coalesce(b.parent_id,0) parent,l.url,l.icon IS NOT NULL icon,"
        "coalesce(nullif(b.title,''),nullif(l.title,''),l.host) label FROM channel_bookmarks b LEFT JOIN link_cards l "
        "ON l.id=b.link_id WHERE b.channel_id=? ORDER BY b.parent_id,b.position,b.id","i",c->channel);
}

Json *channel_resource_data(const Context *c)
{
    Json *out=json_object_new_object();
    add(out,"items",bookmark_list(c));
    add_int(out,"pins",number(c->db,"SELECT count(*) FROM pinned_messages WHERE channel_id=?","i",c->channel));
    return out;
}

static void bookmark_row(Buffer *b,Json *row,Id folder)
{
    Id id=val(row,"id"), link=val(row,"link_id");
    bare_html_format(b, "<div class=\"bookmark-item\" draggable=\"true\" data-bookmark=\"%lld\" data-parent=\"%lld\"><a", id, folder);
    bare_html_attr(b, "href", str(row,"url"));
    bare_html_format(b, " target=\"_blank\" rel=\"noopener noreferrer\" draggable=\"false\" title=\"%s\">", str(row,"url"));
    if (flag(row,"icon")) bare_html_format(b,"<img src=\"/link-icons/%lld\" alt=\"\" loading=\"lazy\">",link);
    else view_icon(b,"link");
    bare_html_format(b, "<span>%s"
                        "</span></a><button type=\"button\" class=\"icon-button\" data-do=\"bookmark-edit\" data-bookmark-id=\"%lld\" "
                        "aria-label=\"Edit bookmark\" title=\"Edit bookmark\">", str(row,"label"), id);
    view_icon(b,"edit");
    bare_html_format(b,"</button></div>");
}

void view_channel_resources(Buffer *b,const Context *c)
{
    bool dm=number(c->db,"SELECT 1 FROM channels WHERE id=? AND kind='dm'","i",c->channel)>0;
    Id pins=number(c->db,"SELECT count(*) FROM pinned_messages WHERE channel_id=?","i",c->channel);
    if (dm && !pins) return;
    Json *bookmarks=bookmark_list(c);
    size_t root_count=0;
    Json *child_offsets=json_object_new_object();
    Id previous=0;
    for (size_t i=0;i<view_count(bookmarks);i++) {
        Id parent=val(view_row(bookmarks,i),"parent");
        if (!parent) root_count++;
        else if (parent!=previous) {
            char key[32];
            snprintf(key,sizeof(key),"%lld",parent);
            add_int(child_offsets,key,(Id)i);
            previous=parent;
        }
    }
    bare_html_format(b,"<div class=\"channel-resources\" aria-label=\"Channel bookmarks and pins\"><div class=\"bookmark-bar\" data-bookmark-root>");
    for (size_t i=0;i<root_count;i++) {
        Json *row=view_row(bookmarks,i);
        Id id=val(row,"id");
        if (!strcmp(str(row,"kind"),"link")) bookmark_row(b,row,0);
        else {
            bare_html_format(b,"<details class=\"bookmark-folder\" draggable=\"true\" data-bookmark=\"%lld\" data-parent=\"0\">"
                "<summary data-drop-folder=\"%lld\">",id,id);
            view_icon(b,"folder-open");
            bare_html_format(b, "<span>%s</span>", str(row,"label"));
            view_icon(b,"chevron-down");
            bare_html_format(b,"</summary><div class=\"bookmark-folder-content\" data-drop-folder=\"%lld\">",id);
            char key[32];
            snprintf(key,sizeof(key),"%lld",id);
            for (size_t j=(size_t)val(child_offsets,key);j<view_count(bookmarks);j++) {
                Json *child=view_row(bookmarks,j);
                if (val(child,"parent")!=id) break;
                bookmark_row(b,child,id);
            }
            bare_html_format(b,"<div class=\"bookmark-folder-actions\"><button type=\"button\" class=\"icon-button\" "
                "data-do=\"bookmark-add\" data-folder=\"%lld\" aria-label=\"Add bookmark to folder\" title=\"Add bookmark\">",id);
            view_icon(b,"plus");
            bare_html_format(b,"</button><button type=\"button\" class=\"icon-button\" data-do=\"bookmark-edit\" data-bookmark-id=\"%lld\" "
                "aria-label=\"Edit folder\" title=\"Edit folder\">",id);
            view_icon(b,"edit");
            bare_html_format(b,"</button></div></div></details>");
        }
    }
    if (!dm) {
        bare_html_format(b,"<button type=\"button\" data-do=\"bookmark-add\" class=\"resource-button\">");
        view_icon(b,"plus");
        bare_html_format(b,view_count(bookmarks)?"<span>Bookmark</span></button>":"<span>Add bookmark</span></button>");
    }
    bare_html_format(b,"</div><button type=\"button\" data-do=\"channel-pins\" class=\"resource-button pins-button\">");
    view_icon(b,"pin");
    if (pins) bare_html_format(b,"<span>%lld pinned</span>",pins);
    else bare_html_format(b,"<span>Pins</span>");
    bare_html_format(b,"</button></div>");
    json_object_put(child_offsets);
    json_object_put(bookmarks);
}

static void bookmark_fields(Buffer *b,const Context *c,Id id)
{
    Json *items=rows(c->db,"SELECT b.kind,b.title,l.url,coalesce(b.parent_id,0) parent FROM channel_bookmarks b "
        "LEFT JOIN link_cards l ON l.id=b.link_id WHERE b.channel_id=? AND b.id=?","ii",c->channel,id);
    Json *row=view_row(items,0);
    Id parent=id?val(row,"parent"):integer(query(c->req,"folder"));
    bool folder=!strcmp(str(row,"kind"),"folder");
    bare_html_format(b,"<div class=\"form-stack bookmark-fields\"><label>Type<select name=\"kind\"%s>"
        "<option value=\"link\"%s>Link</option><option value=\"folder\"%s>Folder</option></select></label>",
        id?" disabled":"",folder?"":" selected",folder?" selected":"");
    if (id) bare_html_format(b,"<input type=\"hidden\" name=\"kind\" value=\"%s\">",folder?"folder":"link");
    bare_html_format(b, "<label>Title<input type=\"text\" name=\"title\" maxlength=\"160\" value=\"%s"
                        "\" placeholder=\"Use the page title\"></label><label data-bookmark-link%s>URL"
                        "<input type=\"url\" name=\"url\" maxlength=\"2048\" placeholder=\"https://example.com\" value=\"%s"
                        "\"></label><label data-bookmark-link%s>Location<select name=\"parent\"><option value=\"0\">Bookmark bar</option>", str(row,"title"), folder?" hidden":"", str(row,"url"), folder?" hidden":"");
    Json *folders=rows(c->db,"SELECT id,title FROM channel_bookmarks WHERE channel_id=? AND kind='folder' ORDER BY position","i",c->channel);
    for (size_t i=0;i<view_count(folders);i++) {
        Json *entry=view_row(folders,i);
        Id key=val(entry,"id");
        bare_html_format(b, "<option value=\"%lld\"%s>%s</option>", key, key==parent?" selected":"", str(entry,"title"));
    }
    bare_html_format(b,"</select></label>");
    if (id) {
        bare_html_format(b,"<div class=\"bookmark-tools\"><button type=\"button\" class=\"secondary\" data-bookmark-direction=\"-1\">Move earlier</button>"
            "<button type=\"button\" class=\"secondary\" data-bookmark-direction=\"1\">Move later</button>"
            "<button type=\"button\" class=\"danger-button\" data-bookmark-delete>Remove %s</button></div>",folder?"folder":"bookmark");
    }
    bare_html_format(b,"</div>");
    json_object_put(folders);
    json_object_put(items);
}

static Json *pinned_messages(const Context *c, Id cursor)
{
    return rows(c->db,"SELECT p.message_id,m.thread_id,m.body,m.created,coalesce(m.original_author,"
        CHAT_SCOPED_NAME("u","up","?3") ",'Former teammate') author FROM pinned_messages p "
        "JOIN messages m ON m.id=p.message_id LEFT JOIN users u ON u.id=m.user_id "
        "LEFT JOIN workspace_profiles up ON up.workspace_id=?4 AND up.user_id=m.user_id WHERE p.channel_id=?1 "
        "AND (?2=0 OR p.message_id<?2) ORDER BY p.message_id DESC LIMIT 21",
        "iiii",c->channel,cursor,(Id)prefers_display_names(c),c->workspace);
}

static void pins_list(Buffer *b,const Context *c)
{
    Id cursor=integer(query(c->req,"before"));
    Json *pins=pinned_messages(c,cursor);
    bare_html_format(b,"<div class=\"pin-list\">");
    if (!view_count(pins)) bare_html_format(b,"<p class=\"feature-empty\">No pinned messages yet.</p>");
    for (size_t i=0;i<view_count(pins) && i<20;i++) {
        Json *entry=view_row(pins,i);
        Id id=val(entry,"message_id");
        bare_html_format(b, "<article class=\"pin-row\"><div><strong>%s"
                            "</strong><small><time data-time=\"%lld\"></time></small><div class=\"message-body pin-text\">", str(entry,"author"), val(entry,"created"));
        message_markup(b,str(entry,"body"),c,prefers_display_names(c));
        bare_html_format(b,"</div></div><div class=\"pin-actions\"><button type=\"button\" class=\"secondary\" data-pin-jump=\"%lld\" "
            "data-thread=\"%lld\">View message</button><button type=\"button\" class=\"icon-button\" "
            "data-unpin=\"%lld\" title=\"Unpin message\" aria-label=\"Unpin message\">",id,val(entry,"thread_id"),id);
        view_icon(b,"x");
        bare_html_format(b,"</button></div></article>");
    }
    if (view_count(pins)>20)
        bare_html_format(b,"<button type=\"button\" class=\"secondary\" data-more-pins=\"%lld\">Load more pins</button>",val(view_row(pins,19),"message_id"));
    bare_html_format(b,"</div>");
    json_object_put(pins);
}
#endif

bare_response *channel_resources(bare_request *r)
{
    bool write=bare_request_method(r)==BARE_POST;
    bookmark_input p;
    if (write && bookmark_input_bind(r,&p)!=BARE_OK)
        return problem(r,422,"Check the bookmark title, web address, or location.");
    Context c;
    if (!context_open(&c,r,write)) return problem(r,404,"Channel resources unavailable.");
    const char *view=query(r,"view");
    bool regular=number(c.db,"SELECT 1 FROM channels WHERE id=? AND kind<>'dm'","i",c.channel)>0;
    if (!channel_joined(c.db,c.channel,c.actor->id) ||
        !number(c.db,"SELECT 1 FROM channels WHERE id=? AND archived IS NULL","i",c.channel) ||
        (!regular && (write || strcmp(view,"pins")))) {
        context_close(&c);
        return problem(r,404,"Channel resources unavailable.");
    }
    if (write) {
        bool saved=save_bookmark(&c,&p) &&
            run_sql(c.db,"UPDATE channels SET revision=revision+1 WHERE id=?","i",c.channel) &&
            context_commit(&c);
        context_close(&c);
        return saved?ok(r):problem(r,422,"Check the bookmark title, web address, or location.");
    }
#ifdef APP_HTML
    if (!strcmp(query(r,"data"),"1")) {
        Json *out;
        if (!strcmp(view,"pins")) {
            Json *pins=pinned_messages(&c,integer(query(r,"before")));
            bool prefer=prefers_display_names(&c);
            for (size_t i=0; i<view_count(pins) && i<20; i++) {
                Json *pin=view_row(pins,i);
                Buffer body={0};
                message_markup(&body,str(pin,"body"),&c,prefer);
                add_text(pin,"body_html",body.data ? body.data : "");
                clear(&body);
            }
            out=pins;
        } else if (!strcmp(view,"edit")) {
            Id id=integer(query(r,"id"));
            Json *items=rows(c.db,"SELECT b.kind,b.title,l.url,coalesce(b.parent_id,0) parent FROM channel_bookmarks b "
                "LEFT JOIN link_cards l ON l.id=b.link_id WHERE b.channel_id=? AND b.id=?","ii",c.channel,id);
            if (id && !view_count(items)) {
                json_object_put(items);
                context_close(&c);
                return problem(r,404,"Bookmark unavailable.");
            }
            out=json_object_new_object();
            add(out,"bookmark",json_object_get(view_row(items,0)));
            json_object_put(items);
            add(out,"folders",rows(c.db,"SELECT id,title FROM channel_bookmarks WHERE channel_id=? AND kind='folder' "
                "ORDER BY position,id","i",c.channel));
        } else out=channel_resource_data(&c);
        context_close(&c);
        return reply(r,out,200);
    }
    Buffer b={0};
    if (!strcmp(view,"pins")) pins_list(&b,&c);
    else if (!strcmp(view,"edit")) {
        Id id=integer(query(r,"id"));
        if (id && !number(c.db,"SELECT 1 FROM channel_bookmarks WHERE channel_id=? AND id=?","ii",c.channel,id)) {
            context_close(&c);
            return problem(r,404,"Bookmark unavailable.");
        }
        bookmark_fields(&b,&c,id);
    } else view_channel_resources(&b,&c);
    context_close(&c);
    return html(r,&b,200);
#else
    context_close(&c);
    return problem(r,404,"Channel resources unavailable.");
#endif
}

#ifdef APP_HTML
bare_response *files_overview(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Workspace access is required.");
    const char *needle=query(r,"q"), *filter=query(r,"filter");
    Id before=integer(query(r,"before"));
    if (strlen(needle)>160 || before<0 || (*filter && strcmp(filter,"all") && strcmp(filter,"mine"))) {
        context_close(&c);
        return problem(r,422,"Check the file search fields.");
    }
    Json *files=rows(c.db,"SELECT f.id,f.public_id,f.name,f.size,f.mime,f.image_color,m.id message,m.thread_id,m.created,c.id channel,c.kind,c.name slug,"
        "coalesce(" CHAT_SCOPED_NAME("u","up","?5") ",m.original_author,'Former teammate') author "
        "FROM files f JOIN messages m ON m.id=f.message_id JOIN channels c ON c.id=m.channel_id "
        "JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 LEFT JOIN users u ON u.id=f.user_id "
        "LEFT JOIN workspace_profiles up ON up.workspace_id=c.workspace_id AND up.user_id=f.user_id "
        "WHERE c.workspace_id=?2 AND f.id<?3 AND (?4='' OR instr(lower(f.name),lower(?4))>0) AND "
        "CASE ?6 WHEN 'all' THEN 1 WHEN 'mine' THEN f.user_id=?1 ELSE f.user_id IS NOT ?1 END ORDER BY f.id DESC LIMIT 41",
        "iiisis",c.actor->id,c.workspace,before?before:9223372036854775807LL,needle,(Id)prefers_display_names(&c),filter);
    context_close(&c);
    if (!strcmp(query(r,"data"),"1")) return reply(r,files,200);
    Buffer b={0};
    bare_html_format(&b,"<section class=\"wide-page files-page\">");
    view_page(&b,"Files",NULL);
    bare_html_format(&b,"<div class=\"directory-card\"><form class=\"files-filters\"><label class=\"dialog-search\">");
    view_icon(&b,"search");
    bare_html_format(&b, "<input type=\"search\" aria-label=\"Search file names\" name=\"q\" maxlength=\"160\" placeholder=\"Search file names\" value=\"%s"
                         "\"></label><select name=\"filter\" aria-label=\"Who shared the file\">", needle);
    view_option(&b,"","Shared with me",!*filter);
    view_option(&b,"mine","Shared by me",!strcmp(filter,"mine"));
    view_option(&b,"all","All files",!strcmp(filter,"all"));
    bare_html_format(&b,"</select><button class=\"primary\">Search</button></form><div class=\"feature-list\">");
    if (!view_count(files)) bare_html_format(&b,"<p class=\"feature-empty\">No matching files.</p>");
    for (size_t i=0;i<view_count(files) && i<40;i++) {
        Json *f=view_row(files,i);
        const char *file=str(f,"public_id");
        Id message=val(f,"message"), thread=val(f,"thread_id");
        bare_html_format(&b,"<article class=\"feature-row shared-file\"><span class=\"directory-channel-icon\">");
        view_icon(&b,"file");
        bare_html_format(&b, "</span><div><a href=\"/files/%s\" data-do=\"open-attachment\" data-chat=\"%lld\" "
                             "data-thread=\"%lld\" data-mime=\"%s\" data-name=\"%s\"><strong>%s</strong></a><small>%s · ", file, val(f,"channel"), thread ? thread : message, str(f,"mime"), str(f,"name"), str(f,"name"), str(f,"author"));
        if (!strcmp(str(f,"kind"),"dm")) bare_html_format(&b,"Direct message");
        else {
            bare_html_format(&b, "#%s", str(f,"slug"));
        }
        bare_html_format(&b," · <time data-local-time=\"%lld\"></time> · ",val(f,"created"));
        view_size(&b,val(f,"size"));
        bare_html_format(&b,"</small></div><div class=\"file-row-actions\"><a class=\"secondary\" href=\"");
        view_conversation_url(&b,c.workspace_key,str(f,"kind"),val(f,"channel"),str(f,"slug"));
        bare_html_format(&b,"?m=%lld",message);
        if (thread) bare_html_format(&b,"&amp;t=%lld",thread);
        bare_html_format(&b,"\" data-file-message=\"%lld\" data-chat=\"%lld\" data-thread=\"%lld\">View message</a>"
            "<a class=\"icon-button\" href=\"/files/%s?download=1\" download aria-label=\"Download\" title=\"Download\">",
            message,val(f,"channel"),thread,file);
        view_icon(&b,"download");
        bare_html_format(&b,"</a></div></article>");
    }
    bare_html_format(&b,"</div><nav class=\"directory-pagination\" aria-label=\"Files pages\">");
    if (before) bare_html_format(&b,"<button type=\"button\" class=\"secondary\" data-file-before=\"0\">First page</button>");
    if (view_count(files)>40)
        bare_html_format(&b,"<button type=\"button\" class=\"secondary\" data-file-before=\"%lld\">Next page</button>",val(view_row(files,39),"id"));
    bare_html_format(&b,"</nav></div></section>");
    json_object_put(files);
    return html(r,&b,200);
}
#endif
