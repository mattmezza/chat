#include "image_preview.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { header_limit = 65536, color_source_limit = 4 * 1024 * 1024, color_pixel_limit = 8000000 };

static unsigned le16(const unsigned char *b) { return b[0] | (unsigned)b[1]<<8; }
static unsigned be16(const unsigned char *b) { return (unsigned)b[0]<<8 | b[1]; }
static unsigned le24(const unsigned char *b) { return le16(b) | (unsigned)b[2]<<16; }
static uint32_t le32(const unsigned char *b) { return le16(b) | (uint32_t)le16(b+2)<<16; }
static uint32_t be32(const unsigned char *b) { return (uint32_t)be16(b)<<16 | be16(b+2); }

static bool rotated_exif(const unsigned char *b, size_t length)
{
    if (length<8) return false;
    bool little=!memcmp(b,"II\x2a\0",4);
    if (!little && memcmp(b,"MM\0\x2a",4)) return false;
    unsigned (*word)(const unsigned char *)=little ? le16 : be16;
    uint32_t (*dword)(const unsigned char *)=little ? le32 : be32;
    uint32_t directory=dword(b+4);
    if (directory>length-2) return false;
    unsigned count=word(b+directory);
    const unsigned char *entry=b+directory+2;
    if (count>(length-directory-2)/12) return false;
    for (unsigned i=0;i<count;i++,entry+=12) {
        if (word(entry)!=0x0112 || word(entry+2)!=3 || dword(entry+4)!=1)
            continue;
        unsigned orientation=word(entry+8);
        return orientation>=5 && orientation<=8;
    }
    return false;
}

static ImagePreview dimensions(unsigned width, unsigned height, bool rotated, bool sample_color)
{
    if (!width || !height || width>32768 || height>32768) return (ImagePreview){0};
    return (ImagePreview){.width=rotated ? height : width,.height=rotated ? width : height,
        .sample_color=sample_color && (uint64_t)width*height<=color_pixel_limit && width<=8192 && height<=8192};
}

static ImagePreview png_dimensions(const unsigned char *b, size_t length)
{
    if (length<33 || memcmp(b,"\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16)) return (ImagePreview){0};
    bool sample_color=b[28]==0, rotated=false;
    for (size_t offset=33;offset+12<=length;) {
        size_t chunk=be32(b+offset);
        const unsigned char *type=b+offset+4;
        if (!memcmp(type,"IDAT",4)) return dimensions(be32(b+16),be32(b+20),rotated,sample_color);
        if (chunk>length-offset-12) break;
        if (!memcmp(type,"acTL",4)) sample_color=false;
        if (!memcmp(type,"eXIf",4)) rotated=rotated_exif(type+4,chunk);
        offset+=12+chunk;
    }
    return (ImagePreview){0};
}

static ImagePreview jpeg_dimensions(const unsigned char *b, size_t length)
{
    if (length<4 || b[0]!=0xff || b[1]!=0xd8) return (ImagePreview){0};
    unsigned width=0, height=0;
    bool rotated=false, sample_color=false;
    for (size_t offset=2;offset<length && b[offset++]==0xff;) {
        while (offset<length && b[offset]==0xff) offset++;
        if (offset+3>length) break;
        unsigned marker=b[offset++], bytes=be16(b+offset);
        if (bytes<2 || bytes>length-offset || marker==0xd9) break;
        if (marker==0xda) return dimensions(width,height,rotated,sample_color);
        if (marker==0xe1 && bytes>=8 && !memcmp(b+offset+2,"Exif\0\0",6))
            rotated=rotated_exif(b+offset+8,bytes-8);
        if (marker>=0xc0 && marker<=0xcf && marker!=0xc4 && marker!=0xc8 && marker!=0xcc && bytes>=8) {
            height=be16(b+offset+3);
            width=be16(b+offset+5);
            sample_color=marker==0xc0 || marker==0xc1;
        }
        offset+=bytes;
    }
    return (ImagePreview){0};
}

static ImagePreview webp_dimensions(const unsigned char *b, size_t length, size_t source)
{
    if (length<25 || memcmp(b,"RIFF",4) || memcmp(b+8,"WEBP",4) || le32(b+4)>source-8 ||
        (uint64_t)le32(b+16)+20>source) return (ImagePreview){0};
    unsigned chunk=le32(b+16);
    if (!memcmp(b+12,"VP8X",4) && length>=30 && chunk==10 && !(b[20]&8)) {
        /* EXIF can rotate the canvas and can follow a large frame. Leave that case to the browser. */
        return dimensions(le24(b+24)+1,le24(b+27)+1,false,false);
    }
    if (!memcmp(b+12,"VP8L",4) && chunk>=5 && b[20]==0x2f) {
        uint32_t bits=le32(b+21);
        if (!(bits>>29)) return dimensions((bits&0x3fff)+1,((bits>>14)&0x3fff)+1,false,false);
    }
    if (!memcmp(b+12,"VP8 ",4) && length>=30 && chunk>=10 && !(b[20]&1) && !memcmp(b+23,"\x9d\x01\x2a",3))
        return dimensions(le16(b+26)&0x3fff,le16(b+28)&0x3fff,false,false);
    return (ImagePreview){0};
}

ImagePreview image_preview_probe(bare_request *r, const bare_part *part, const char *mime, size_t length)
{
    bool png=!strcmp(mime,"image/png"), jpeg=!strcmp(mime,"image/jpeg");
    bool gif=!strcmp(mime,"image/gif"), webp=!strcmp(mime,"image/webp");
    if (!png && !jpeg && !gif && !webp) return (ImagePreview){0};
    size_t limit=png || jpeg ? header_limit : 32;
    if (limit>length) limit=length;
    unsigned char *buffer=malloc(limit);
    if (!buffer) return (ImagePreview){0};
    size_t read=0;
    bare_status status=part ? bare_part_read(part,0,(char *)buffer,limit,&read) :
        bare_upload_read(r,0,(char *)buffer,limit,&read);
    ImagePreview info={0};
    if (status==BARE_OK) {
        if (png) info=png_dimensions(buffer,read);
        else if (jpeg) info=jpeg_dimensions(buffer,read);
        else if (webp) info=webp_dimensions(buffer,read,length);
        else if (read>=13 && (!memcmp(buffer,"GIF87a",6) || !memcmp(buffer,"GIF89a",6)))
            info=dimensions(le16(buffer+6),le16(buffer+8),false,false);
    }
    free(buffer);
    info.sample_color=info.sample_color && length<=color_source_limit;
    return info;
}

#ifdef APP_IMAGES
#include "bare_image.h"
#include <png.h>

static Id representative_color(const bare_thumbnail *thumbnail)
{
    png_image image={.version=PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_memory(&image,thumbnail->png.data,thumbnail->png.len)) return -1;
    unsigned char pixels[16*16*4];
    image.format=PNG_FORMAT_RGBA;
    bool loaded=image.width<=16 && image.height<=16 && png_image_finish_read(&image,NULL,pixels,0,NULL);
    size_t count=(size_t)image.width*image.height;
    png_image_free(&image);
    if (!loaded) return -1;
    unsigned red=0, green=0, blue=0, weight=0;
    for (size_t i=0;i<count;i++) {
        const unsigned char *pixel=pixels+4*i;
        unsigned alpha=pixel[3];
        weight+=alpha;
        red+=pixel[0]*alpha;
        green+=pixel[1]*alpha;
        blue+=pixel[2]*alpha;
    }
    return weight ? (red/weight)<<16 | (green/weight)<<8 | (blue/weight) : -1LL;
}
#endif

bool image_preview_enqueue(const Context *c, Id file)
{
#ifdef APP_IMAGES
    char payload[24];
    int length=snprintf(payload,sizeof(payload),"%lld",file);
    const bare_job_input job={.kind=BARE_STR("attachment_color"),.payload={payload,(size_t)length},
        .locale=BARE_STR("en"),.max_attempts=2};
    return bare_job_enqueue(context_tx(c),&job)==BARE_OK;
#else
    (void)c;
    (void)file;
    return true;
#endif
}

bare_status image_preview_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
#ifdef APP_IMAGES
    const app_state *app=context;
    Id file=integer(job->payload), backend=0;
    char object[65]="";
    size_t length=0;
    bare_tx *tx;
    sqlite3 *db=db_begin(app,false,&tx);
    if (!db) return BARE_IO;
    sqlite3_stmt *row=sql(db,"SELECT f.object_key,f.storage,f.size FROM files f JOIN messages m ON m.id=f.message_id "
        "WHERE f.id=? AND f.image_color IS NULL AND f.storage IN(1,2) AND f.size BETWEEN 1 AND ? "
        "AND f.image_width>0 AND f.image_height>0 AND m.deleted_at IS NULL","ii",file,(Id)color_source_limit);
    int status=row ? sqlite3_step(row) : SQLITE_ERROR;
    if (status==SQLITE_ROW) {
        snprintf(object,sizeof(object),"%s",col(row,0));
        backend=sqlite3_column_int64(row,1);
        length=(size_t)sqlite3_column_int64(row,2);
    }
    sqlite3_finalize(row);
    db_end(tx,false);
    if (status!=SQLITE_ROW) return status==SQLITE_DONE ? BARE_OK : BARE_IO;
    int fd=storage_read(app,NULL,object,backend,length,NULL,0);
    if (fd<0) return BARE_IO;
    bare_thumbnail thumbnail;
    const bare_thumbnail_options options={.edge=16,.max_pixels=color_pixel_limit,.max_source=color_source_limit,.max_output=8192};
    bare_status sampled=bare_image_thumbnail(fd,&options,&thumbnail);
    close(fd);
    if (sampled!=BARE_OK) return sampled==BARE_IO ? BARE_IO : BARE_OK;
    Id rgb=representative_color(&thumbnail);
    bare_thumbnail_destroy(&thumbnail);
    if (rgb<0) return BARE_OK;
    db=db_begin(app,true,&tx);
    if (!db) return BARE_IO;
    bool saved=run_sql(db,"UPDATE files SET image_color=? WHERE id=? AND object_key=? AND image_color IS NULL "
        "AND EXISTS(SELECT 1 FROM messages m WHERE m.id=files.message_id AND m.deleted_at IS NULL)","iis",rgb,file,object);
    return db_end(tx,saved) ? BARE_OK : BARE_IO;
#else
    (void)context;
    (void)job;
    return BARE_OK;
#endif
}
