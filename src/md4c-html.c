/*
 * MD4C: Markdown parser for C
 * (https://github.com/mity/md4c)
 *
 * Copyright (c) 2016-2026 Martin Mitáš
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "safec.h"
#include "md4c-html.h"
#include "entity.h"


#ifdef _WIN32
    #define snprintf _snprintf
#endif

/* For falling through case labels in switch statements. */
#if defined __clang__ && __clang_major__ >= 12
    #define MD_FALLTHROUGH()        ;__attribute__((fallthrough))
#elif defined __GNUC__ && __GNUC__ >= 7
    #define MD_FALLTHROUGH()        ;__attribute__((fallthrough))
#else
    #define MD_FALLTHROUGH()        ((void)0)
#endif



typedef struct MD_HTML_tag MD_HTML;
typedef void (*APPEND_FN)(MD_HTML*, const MD_CHAR* __counted_by(size), MD_SIZE size);
struct MD_HTML_tag {
    void (*process_output)(const MD_CHAR* __counted_by(size), MD_SIZE size, void* _Nullable);
    void* _Unchecked _Nullable userdata;
    unsigned flags;
    int image_nesting_level;
    char escape_map[256];
};

#define NEED_HTML_ESC_FLAG   0x1
#define NEED_URL_ESC_FLAG    0x2


/*****************************************
 ***  HTML rendering helper functions  ***
 *****************************************/

#define ISDIGIT(ch)     ('0' <= (ch) && (ch) <= '9')
#define ISLOWER(ch)     ('a' <= (ch) && (ch) <= 'z')
#define ISUPPER(ch)     ('A' <= (ch) && (ch) <= 'Z')
#define ISALNUM(ch)     (ISLOWER(ch) || ISUPPER(ch) || ISDIGIT(ch))


static inline void
render_verbatim(MD_HTML* r, const MD_CHAR* __counted_by(size) text, MD_SIZE size)
{
    __unsafe { r->process_output(text, size, r->userdata); }
}

static inline void
render_cstr(MD_HTML* r, const char* __null_terminated str)
{
    const char* __indexable p = __null_terminated_to_indexable(str);
    MD_SIZE n = (MD_SIZE) strlen(str);
    render_verbatim(r, p, n);
}

/* Keep this as a macro. Most compiler should then be smart enough to replace
 * the strlen() call with a compile-time constant if the string is a C literal. */
#define RENDER_VERBATIM(r, verbatim)                                    \
        render_cstr((r), (verbatim))


static void
render_html_escaped(MD_HTML* r, const MD_CHAR* __counted_by(size) data, MD_SIZE size)
{
    MD_OFFSET beg = 0;
    MD_OFFSET off = 0;

    /* Some characters need to be escaped in normal HTML text. */
    #define NEED_HTML_ESC(ch)   (r->escape_map[(unsigned char)(ch)] & NEED_HTML_ESC_FLAG)

    while(1) {
        /* Optimization: Use some loop unrolling. */
        while(off + 3 < size  &&  !NEED_HTML_ESC(data[off+0])  &&  !NEED_HTML_ESC(data[off+1])
                              &&  !NEED_HTML_ESC(data[off+2])  &&  !NEED_HTML_ESC(data[off+3]))
            off += 4;
        while(off < size  &&  !NEED_HTML_ESC(data[off]))
            off++;

        if(off > beg)
            render_verbatim(r, data + beg, off - beg);

        if(off < size) {
            switch(data[off]) {
                case '"':   RENDER_VERBATIM(r, "&quot;"); break;
                case '&':   RENDER_VERBATIM(r, "&amp;"); break;
                case '\'':  RENDER_VERBATIM(r, "&#x27;"); break;
                case '<':   RENDER_VERBATIM(r, "&lt;"); break;
                case '>':   RENDER_VERBATIM(r, "&gt;"); break;
            }
            off++;
        } else {
            break;
        }
        beg = off;
    }
}

static void
render_url_escaped(MD_HTML* r, const MD_CHAR* __counted_by(size) data, MD_SIZE size)
{
    static const MD_CHAR hex_chars[] = "0123456789ABCDEF";
    MD_OFFSET beg = 0;
    MD_OFFSET off = 0;

    /* Some characters need to be escaped in URL attributes. */
    #define NEED_URL_ESC(ch)    (r->escape_map[(unsigned char)(ch)] & NEED_URL_ESC_FLAG)

    while(1) {
        while(off < size  &&  !NEED_URL_ESC(data[off]))
            off++;
        if(off > beg)
            render_verbatim(r, data + beg, off - beg);

        if(off < size) {
            char hex[3];

            switch(data[off]) {
                case '&':   RENDER_VERBATIM(r, "&amp;"); break;
                default:
                    hex[0] = '%';
                    hex[1] = hex_chars[((unsigned)data[off] >> 4) & 0xf];
                    hex[2] = hex_chars[((unsigned)data[off] >> 0) & 0xf];
                    render_verbatim(r, hex, 3);
                    break;
            }
            off++;
        } else {
            break;
        }

        beg = off;
    }
}

static unsigned
hex_val(char ch)
{
    if('0' <= ch && ch <= '9')
        return ch - '0';
    if('A' <= ch && ch <= 'Z')
        return ch - 'A' + 10;
    else
        return ch - 'a' + 10;
}

static void
render_utf8_codepoint(MD_HTML* r, unsigned codepoint,
                      APPEND_FN fn_append)
{
    static const MD_CHAR utf8_replacement_char[] = { (char)0xef, (char)0xbf, (char)0xbd };

    char utf8[4];
    size_t n;

    if(codepoint <= 0x7f) {
        n = 1;
        utf8[0] = codepoint;
    } else if(codepoint <= 0x7ff) {
        n = 2;
        utf8[0] = 0xc0 | ((codepoint >>  6) & 0x1f);
        utf8[1] = 0x80 + ((codepoint >>  0) & 0x3f);
    } else if(codepoint <= 0xffff) {
        n = 3;
        utf8[0] = 0xe0 | ((codepoint >> 12) & 0xf);
        utf8[1] = 0x80 + ((codepoint >>  6) & 0x3f);
        utf8[2] = 0x80 + ((codepoint >>  0) & 0x3f);
    } else {
        n = 4;
        utf8[0] = 0xf0 | ((codepoint >> 18) & 0x7);
        utf8[1] = 0x80 + ((codepoint >> 12) & 0x3f);
        utf8[2] = 0x80 + ((codepoint >>  6) & 0x3f);
        utf8[3] = 0x80 + ((codepoint >>  0) & 0x3f);
    }

    if(0 < codepoint  &&  codepoint <= 0x10ffff
            &&  (codepoint < 0xd800 || codepoint > 0xdfff))
        fn_append(r, utf8, (MD_SIZE)n);
    else
        fn_append(r, utf8_replacement_char, 3);
}

/* Translate entity to its UTF-8 equivalent, or output the verbatim one
 * if such entity is unknown (or if the translation is disabled). */
static void
render_entity(MD_HTML* r, const MD_CHAR* __counted_by(size) text, MD_SIZE size,
              APPEND_FN fn_append)
{
    if(r->flags & MD_HTML_FLAG_VERBATIM_ENTITIES) {
        render_verbatim(r, text, size);
        return;
    }

    /* We assume UTF-8 output is what is desired. */
    if(size > 3 && text[1] == '#') {
        unsigned codepoint = 0;

        if(text[2] == 'x' || text[2] == 'X') {
            /* Hexadecimal entity (e.g. "&#x1234abcd;")). */
            MD_SIZE i;
            for(i = 3; i < size-1; i++)
                codepoint = 16 * codepoint + hex_val(text[i]);
        } else {
            /* Decimal entity (e.g. "&1234;") */
            MD_SIZE i;
            for(i = 2; i < size-1; i++)
                codepoint = 10 * codepoint + (text[i] - '0');
        }

        render_utf8_codepoint(r, codepoint, fn_append);
        return;
    } else {
        /* Named entity (e.g. "&nbsp;"). */
        const ENTITY* ent;

        ent = entity_lookup(text, size);
        if(ent != NULL) {
            render_utf8_codepoint(r, ent->codepoints[0], fn_append);
            if(ent->codepoints[1])
                render_utf8_codepoint(r, ent->codepoints[1], fn_append);
            return;
        }
    }

    fn_append(r, text, size);
}

/* MD_ATTRIBUTE keeps its text, and the number of substrings, implicit:
 * substr_offsets is ascending and ends with an offset equal to size, and
 * substr_types has one entry per substring. The __unsafe blocks in these four
 * functions are the only reads of those pointers; render_attribute_parts is
 * bounds-checked. */
__unsafe static MD_SIZE
attribute_offset_count(const MD_ATTRIBUTE* attr)
{
    MD_SIZE n = 0;

    /* The loop stops at the terminating offset, so it reads only what md4c.c wrote. */
    const MD_OFFSET* offs = __unsafe_forge_bidi_indexable(const MD_OFFSET*, attr->substr_offsets, UINT_MAX);
    while(offs[n] < attr->size)
        n++;
    return n + 1;
}

static const MD_TEXTTYPE* __counted_by(m - 1)
attribute_types(const MD_ATTRIBUTE* attr, MD_SIZE m)
{
    /* m - 1 substrings, one type each. */
    __unsafe { return __unsafe_forge_bidi_indexable(const MD_TEXTTYPE*, attr->substr_types, (m - 1) * sizeof(MD_TEXTTYPE)); }
}

static const MD_OFFSET* __counted_by(m)
attribute_offsets(const MD_ATTRIBUTE* attr, MD_SIZE m)
{
    /* m - 1 substrings plus the terminating offset. */
    __unsafe { return __unsafe_forge_bidi_indexable(const MD_OFFSET*, attr->substr_offsets, m * sizeof(MD_OFFSET)); }
}

/* The text of an attribute: size characters, or null. */
static const MD_CHAR* _Nullable __counted_by_or_null(size)
attribute_text(const MD_ATTRIBUTE* attr, MD_SIZE size)
{
    __unsafe { return __unsafe_forge_bidi_indexable(const MD_CHAR* _Nullable, attr->text, size); }
}

static void
render_attribute_parts(MD_HTML* r,
                       const MD_CHAR* _Nullable __counted_by_or_null(size) text, MD_SIZE size,
                       const MD_TEXTTYPE* __counted_by(m - 1) types,
                       const MD_OFFSET* __counted_by(m) offsets, MD_SIZE m,
                       APPEND_FN fn_append)
{
    MD_SIZE i;

    if(text == NULL)
        return;

    for(i = 0; i + 1 < m; i++) {
        MD_TEXTTYPE type = types[i];
        MD_OFFSET off = offsets[i];
        MD_SIZE len = offsets[i+1] - off;
        _Slice(const MD_CHAR, sub, text, off, len);

        switch(type) {
            case MD_TEXT_NULLCHAR:  render_utf8_codepoint(r, 0x0000, render_verbatim); break;
            case MD_TEXT_ENTITY:    render_entity(r, sub, sub_n, fn_append); break;
            default:                fn_append(r, sub, sub_n); break;
        }
    }
}

static void
render_attribute(MD_HTML* r, const MD_ATTRIBUTE* attr,
                 APPEND_FN fn_append)
{
    MD_SIZE m = attribute_offset_count(attr);

    render_attribute_parts(r, attribute_text(attr, attr->size), attr->size,
                           attribute_types(attr, m), attribute_offsets(attr, m), m,
                           fn_append);
}


/* md4c.c passes a pointer to the matching DETAIL struct for each block and span
 * type that has one, and the renderer userdata is the MD_HTML given to md_parse().
 * Each helper is the only unchecked step for its type; NULL is trapped. */
__unsafe static MD_HTML*
html_from_user(void* _Nullable user)
{
    if(user == NULL) __builtin_trap();
    return user;
}

__unsafe static void*
user_from_html(MD_HTML* r)
{
    return r;
}

#define DETAIL_FROM(T) \
    __unsafe static const T* detail_##T(void* _Nullable detail) \
    { if(detail == NULL) __builtin_trap(); return detail; }

DETAIL_FROM(MD_BLOCK_OL_DETAIL)
DETAIL_FROM(MD_BLOCK_LI_DETAIL)
DETAIL_FROM(MD_BLOCK_H_DETAIL)
DETAIL_FROM(MD_BLOCK_CODE_DETAIL)
DETAIL_FROM(MD_BLOCK_TD_DETAIL)
DETAIL_FROM(MD_BLOCK_FOOTNOTE_DEF_DETAIL)
DETAIL_FROM(MD_BLOCK_ADMONITION_DETAIL)
DETAIL_FROM(MD_BLOCK_BLANK_DETAIL)
DETAIL_FROM(MD_SPAN_A_DETAIL)
DETAIL_FROM(MD_SPAN_IMG_DETAIL)
DETAIL_FROM(MD_SPAN_WIKILINK_DETAIL)
DETAIL_FROM(MD_SPAN_FOOTNOTE_REF_DETAIL)

static void
render_open_ol_block(MD_HTML* r, const MD_BLOCK_OL_DETAIL* det)
{
    char buf[64];

    if(det->start == 1) {
        RENDER_VERBATIM(r, "<ol>\n");
        return;
    }

    snprintf(buf, sizeof(buf), "<ol start=\"%u\">\n", det->start);
    render_verbatim(r, buf, (MD_SIZE) strlen(buf));
}

static void
render_open_li_block(MD_HTML* r, const MD_BLOCK_LI_DETAIL* det)
{
    if(det->is_task) {
        RENDER_VERBATIM(r, "<li class=\"task-list-item\">"
                          "<input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled");
        if(r->flags & MD_HTML_FLAG_XHTML) RENDER_VERBATIM(r, "=\"true\"");
        if(det->task_mark == 'x' || det->task_mark == 'X') {
            RENDER_VERBATIM(r, " checked");
            if(r->flags & MD_HTML_FLAG_XHTML) RENDER_VERBATIM(r, "=\"true\"");
        }
        RENDER_VERBATIM(r, (r->flags & MD_HTML_FLAG_XHTML) ? " />" : ">");
    } else {
        RENDER_VERBATIM(r, "<li>");
    }
}

static void
render_open_code_block(MD_HTML* r, const MD_BLOCK_CODE_DETAIL* det)
{
    RENDER_VERBATIM(r, "<pre><code");

    /* If known, output the HTML 5 attribute class="language-LANGNAME". */
    const MD_CHAR* _Nullable lang = attribute_text(&det->lang, det->lang.size);
    if(lang != NULL) {
        RENDER_VERBATIM(r, " class=\"");
        if(det->lang.size < 9  ||  memcmp(lang, "language-", 9) != 0) {
            RENDER_VERBATIM(r, "language-");
        }
        render_attribute(r, &det->lang, render_html_escaped);
        RENDER_VERBATIM(r, "\"");
    }

    RENDER_VERBATIM(r, ">");
}

static void
render_open_td_block(MD_HTML* r, const char* cell_type, const MD_BLOCK_TD_DETAIL* det)
{
    RENDER_VERBATIM(r, "<");
    RENDER_VERBATIM(r, cell_type);

    switch(det->align) {
        case MD_ALIGN_LEFT:     RENDER_VERBATIM(r, " align=\"left\">"); break;
        case MD_ALIGN_CENTER:   RENDER_VERBATIM(r, " align=\"center\">"); break;
        case MD_ALIGN_RIGHT:    RENDER_VERBATIM(r, " align=\"right\">"); break;
        default:                RENDER_VERBATIM(r, ">"); break;
    }
}

static void
render_open_admonition_block(MD_HTML* r, const MD_BLOCK_ADMONITION_DETAIL* det)
{
    RENDER_VERBATIM(r, "<div class=\"admonition-");
    render_attribute(r, &det->type, render_html_escaped);
    RENDER_VERBATIM(r, "\">");
    RENDER_VERBATIM(r, "<p class=\"admonition-title\">");
    render_attribute(r, &det->type, render_html_escaped);
    RENDER_VERBATIM(r, "</p>");
}

static void
render_open_a_span(MD_HTML* r, const MD_SPAN_A_DETAIL* det)
{
    RENDER_VERBATIM(r, "<a href=\"");
    render_attribute(r, &det->href, render_url_escaped);

    if(det->title.text != NULL) {
        RENDER_VERBATIM(r, "\" title=\"");
        render_attribute(r, &det->title, render_html_escaped);
    }

    RENDER_VERBATIM(r, "\">");
}

static void
render_open_img_span(MD_HTML* r, const MD_SPAN_IMG_DETAIL* det)
{
    RENDER_VERBATIM(r, "<img src=\"");
    render_attribute(r, &det->src, render_url_escaped);

    RENDER_VERBATIM(r, "\" alt=\"");
}

static void
render_close_img_span(MD_HTML* r, const MD_SPAN_IMG_DETAIL* det)
{
    if(det->title.text != NULL) {
        RENDER_VERBATIM(r, "\" title=\"");
        render_attribute(r, &det->title, render_html_escaped);
    }

    RENDER_VERBATIM(r, (r->flags & MD_HTML_FLAG_XHTML) ? "\" />" : "\">");
}

static void
render_open_wikilink_span(MD_HTML* r, const MD_SPAN_WIKILINK_DETAIL* det)
{
    RENDER_VERBATIM(r, "<x-wikilink data-target=\"");
    render_attribute(r, &det->target, render_html_escaped);

    RENDER_VERBATIM(r, "\">");
}


/**************************************
 ***  HTML renderer implementation  ***
 **************************************/

static void
render_open_footnote_ref_span(MD_HTML* r, const MD_SPAN_FOOTNOTE_REF_DETAIL* det)
{
    char buf[128];

    snprintf(buf, sizeof(buf), "<sup><a href=\"#fn-%u\" id=\"fnref-%u-%u\">%u</a></sup>",
             det->id, det->id, det->ref_id, det->id);
    render_verbatim(r, buf, (MD_SIZE) strlen(buf));
}

static void
render_open_footnote_def_block(MD_HTML* r, const MD_BLOCK_FOOTNOTE_DEF_DETAIL* det)
{
    char buf[64];

    snprintf(buf, sizeof(buf), "<li id=\"fn-%u\">\n", det->id);
    render_verbatim(r, buf, (MD_SIZE) strlen(buf));
}

static void
render_close_footnote_def_block(MD_HTML* r, const MD_BLOCK_FOOTNOTE_DEF_DETAIL* det)
{
    char buf[128];
    unsigned int ref_index;

    for(ref_index = 1; ref_index <= det->ref_count; ref_index++) {
        if(ref_index > 1)
            RENDER_VERBATIM(r, " ");
        snprintf(buf, sizeof(buf), "<a href=\"#fnref-%u-%u\" class=\"footnote-backref\">&#8617;</a>",
                 det->id, ref_index);
        render_verbatim(r, buf, (MD_SIZE) strlen(buf));
    }

    RENDER_VERBATIM(r, "\n</li>\n");
}

static void
render_blank_block(MD_HTML* r, const MD_BLOCK_BLANK_DETAIL* det)
{
    unsigned i;
    /* The first blank line is the ordinary block separation CommonMark already
     * implies; render only the surplus (line_count - 1) as <br>. */
    for(i = 1; i < det->line_count; i++)
        RENDER_VERBATIM(r, (r->flags & MD_HTML_FLAG_XHTML) ? "<br/>\n" : "<br>\n");
}

static int
enter_block_callback(MD_BLOCKTYPE type, void* _Nullable detail, void* _Nullable userdata)
{
    static const char* _Static const head[6] = { "<h1>", "<h2>", "<h3>", "<h4>", "<h5>", "<h6>" };
    MD_HTML* r = html_from_user(userdata);

    switch(type) {
        case MD_BLOCK_DOC:      /* noop */ break;
        case MD_BLOCK_QUOTE:    RENDER_VERBATIM(r, "<blockquote>\n"); break;
        case MD_BLOCK_UL:       RENDER_VERBATIM(r, "<ul>\n"); break;
        case MD_BLOCK_OL:       render_open_ol_block(r, detail_MD_BLOCK_OL_DETAIL(detail)); break;
        case MD_BLOCK_LI:       render_open_li_block(r, detail_MD_BLOCK_LI_DETAIL(detail)); break;
        case MD_BLOCK_HR:       RENDER_VERBATIM(r, (r->flags & MD_HTML_FLAG_XHTML) ? "<hr />\n" : "<hr>\n"); break;
        case MD_BLOCK_H:        RENDER_VERBATIM(r, head[(detail_MD_BLOCK_H_DETAIL(detail))->level - 1]); break;
        case MD_BLOCK_CODE:     render_open_code_block(r, detail_MD_BLOCK_CODE_DETAIL(detail)); break;
        case MD_BLOCK_HTML:     /* noop */ break;
        case MD_BLOCK_P:        RENDER_VERBATIM(r, "<p>"); break;
        case MD_BLOCK_TABLE:    RENDER_VERBATIM(r, "<table>\n"); break;
        case MD_BLOCK_THEAD:    RENDER_VERBATIM(r, "<thead>\n"); break;
        case MD_BLOCK_TBODY:    RENDER_VERBATIM(r, "<tbody>\n"); break;
        case MD_BLOCK_TR:       RENDER_VERBATIM(r, "<tr>\n"); break;
        case MD_BLOCK_TH:       render_open_td_block(r, "th", detail_MD_BLOCK_TD_DETAIL(detail)); break;
        case MD_BLOCK_TD:       render_open_td_block(r, "td", detail_MD_BLOCK_TD_DETAIL(detail)); break;
        case MD_BLOCK_FOOTNOTE_DEF_SECTION: RENDER_VERBATIM(r, "<section class=\"footnotes\">\n<ol>\n"); break;
        case MD_BLOCK_FOOTNOTE_DEF: render_open_footnote_def_block(r, detail_MD_BLOCK_FOOTNOTE_DEF_DETAIL(detail)); break;
        case MD_BLOCK_ADMONITION:   render_open_admonition_block(r, detail_MD_BLOCK_ADMONITION_DETAIL(detail)); break;
        case MD_BLOCK_BLANK:    render_blank_block(r, detail_MD_BLOCK_BLANK_DETAIL(detail)); break;
    }

    return 0;
}

static int
leave_block_callback(MD_BLOCKTYPE type, void* _Nullable detail, void* _Nullable userdata)
{
    static const char* _Static const head[6] = { "</h1>\n", "</h2>\n", "</h3>\n", "</h4>\n", "</h5>\n", "</h6>\n" };
    MD_HTML* r = html_from_user(userdata);

    switch(type) {
        case MD_BLOCK_DOC:      /* noop */ break;
        case MD_BLOCK_QUOTE:    RENDER_VERBATIM(r, "</blockquote>\n"); break;
        case MD_BLOCK_UL:       RENDER_VERBATIM(r, "</ul>\n"); break;
        case MD_BLOCK_OL:       RENDER_VERBATIM(r, "</ol>\n"); break;
        case MD_BLOCK_LI:       RENDER_VERBATIM(r, "</li>\n"); break;
        case MD_BLOCK_HR:       /*noop*/ break;
        case MD_BLOCK_H:        RENDER_VERBATIM(r, head[(detail_MD_BLOCK_H_DETAIL(detail))->level - 1]); break;
        case MD_BLOCK_CODE:     RENDER_VERBATIM(r, "</code></pre>\n"); break;
        case MD_BLOCK_HTML:     /* noop */ break;
        case MD_BLOCK_P:        RENDER_VERBATIM(r, "</p>\n"); break;
        case MD_BLOCK_TABLE:    RENDER_VERBATIM(r, "</table>\n"); break;
        case MD_BLOCK_THEAD:    RENDER_VERBATIM(r, "</thead>\n"); break;
        case MD_BLOCK_TBODY:    RENDER_VERBATIM(r, "</tbody>\n"); break;
        case MD_BLOCK_TR:       RENDER_VERBATIM(r, "</tr>\n"); break;
        case MD_BLOCK_TH:       RENDER_VERBATIM(r, "</th>\n"); break;
        case MD_BLOCK_TD:       RENDER_VERBATIM(r, "</td>\n"); break;
        case MD_BLOCK_FOOTNOTE_DEF_SECTION: RENDER_VERBATIM(r, "</ol>\n</section>\n"); break;
        case MD_BLOCK_FOOTNOTE_DEF: render_close_footnote_def_block(r, detail_MD_BLOCK_FOOTNOTE_DEF_DETAIL(detail)); break;
        case MD_BLOCK_ADMONITION:   RENDER_VERBATIM(r, "</div>\n"); break;
        case MD_BLOCK_BLANK:    /* noop (fully emitted on enter) */ break;
    }

    return 0;
}

static int
enter_span_callback(MD_SPANTYPE type, void* _Nullable detail, void* _Nullable userdata)
{
    MD_HTML* r = html_from_user(userdata);
    int inside_img = (r->image_nesting_level > 0);

    /* We are inside a Markdown image label. Markdown allows to use any emphasis
     * and other rich contents in that context similarly as in any link label.
     *
     * However, unlike in the case of links (where that contents becomescontents
     * of the <a>...</a> tag), in the case of images the contents is supposed to
     * fall into the attribute alt: <img alt="...">.
     *
     * In that context we naturally cannot output nested HTML tags. So lets
     * suppress them and only output the plain text (i.e. what falls into text()
     * callback).
     *
     * CommonMark specification declares this a recommended practice for HTML
     * output.
     */
    if(type == MD_SPAN_IMG)
        r->image_nesting_level++;
    if(inside_img)
        return 0;

    switch(type) {
        case MD_SPAN_EM:                RENDER_VERBATIM(r, "<em>"); break;
        case MD_SPAN_STRONG:            RENDER_VERBATIM(r, "<strong>"); break;
        case MD_SPAN_U:                 RENDER_VERBATIM(r, "<u>"); break;
        case MD_SPAN_A:                 render_open_a_span(r, detail_MD_SPAN_A_DETAIL(detail)); break;
        case MD_SPAN_IMG:               render_open_img_span(r, detail_MD_SPAN_IMG_DETAIL(detail)); break;
        case MD_SPAN_CODE:              RENDER_VERBATIM(r, "<code>"); break;
        case MD_SPAN_INS:               RENDER_VERBATIM(r, "<ins>"); break;
        case MD_SPAN_DEL:               RENDER_VERBATIM(r, "<del>"); break;
        case MD_SPAN_SPOILER:           RENDER_VERBATIM(r, "<x-spoiler>"); break;
        case MD_SPAN_SUPERSCRIPT:       RENDER_VERBATIM(r, "<sup>"); break;
        case MD_SPAN_SUBSCRIPT:         RENDER_VERBATIM(r, "<sub>"); break;
        case MD_SPAN_MARK:              RENDER_VERBATIM(r, "<mark>"); break;
        case MD_SPAN_LATEXMATH:         RENDER_VERBATIM(r, "<x-equation>"); break;
        case MD_SPAN_LATEXMATH_DISPLAY: RENDER_VERBATIM(r, "<x-equation type=\"display\">"); break;
        case MD_SPAN_WIKILINK:          render_open_wikilink_span(r, detail_MD_SPAN_WIKILINK_DETAIL(detail)); break;
        case MD_SPAN_FOOTNOTE_REF:      render_open_footnote_ref_span(r, detail_MD_SPAN_FOOTNOTE_REF_DETAIL(detail)); break;
    }

    return 0;
}

static int
leave_span_callback(MD_SPANTYPE type, void* _Nullable detail, void* _Nullable userdata)
{
    MD_HTML* r = html_from_user(userdata);

    if(type == MD_SPAN_IMG)
        r->image_nesting_level--;
    if(r->image_nesting_level > 0)
        return 0;

    switch(type) {
        case MD_SPAN_EM:                RENDER_VERBATIM(r, "</em>"); break;
        case MD_SPAN_STRONG:            RENDER_VERBATIM(r, "</strong>"); break;
        case MD_SPAN_U:                 RENDER_VERBATIM(r, "</u>"); break;
        case MD_SPAN_A:                 RENDER_VERBATIM(r, "</a>"); break;
        case MD_SPAN_IMG:               render_close_img_span(r, detail_MD_SPAN_IMG_DETAIL(detail)); break;
        case MD_SPAN_CODE:              RENDER_VERBATIM(r, "</code>"); break;
        case MD_SPAN_INS:               RENDER_VERBATIM(r, "</ins>"); break;
        case MD_SPAN_DEL:               RENDER_VERBATIM(r, "</del>"); break;
        case MD_SPAN_SPOILER:           RENDER_VERBATIM(r, "</x-spoiler>"); break;
        case MD_SPAN_SUPERSCRIPT:       RENDER_VERBATIM(r, "</sup>"); break;
        case MD_SPAN_SUBSCRIPT:         RENDER_VERBATIM(r, "</sub>"); break;
        case MD_SPAN_MARK:              RENDER_VERBATIM(r, "</mark>"); break;
        case MD_SPAN_LATEXMATH:         MD_FALLTHROUGH();
        case MD_SPAN_LATEXMATH_DISPLAY: RENDER_VERBATIM(r, "</x-equation>"); break;
        case MD_SPAN_WIKILINK:          RENDER_VERBATIM(r, "</x-wikilink>"); break;
        case MD_SPAN_FOOTNOTE_REF:      /* noop: enter_span already emitted full HTML */ break;
    }

    return 0;
}

static int
text_callback(MD_TEXTTYPE type, const MD_CHAR* __counted_by(size) text, MD_SIZE size, void* _Nullable userdata)
{
    MD_HTML* r = html_from_user(userdata);

    switch(type) {
        case MD_TEXT_NULLCHAR:  render_utf8_codepoint(r, 0x0000, render_verbatim); break;
        case MD_TEXT_BR:        RENDER_VERBATIM(r, (r->image_nesting_level == 0
                                        ? ((r->flags & MD_HTML_FLAG_XHTML) ? "<br />\n" : "<br>\n")
                                        : " "));
                                break;
        case MD_TEXT_SOFTBR:    RENDER_VERBATIM(r, (r->image_nesting_level == 0 ? "\n" : " ")); break;
        case MD_TEXT_HTML:      /* When inside a Markdown image label, the text falls into
                                 * the alt="..." attribute opened by render_open_img_span().
                                 * Raw HTML must be escaped there, exactly like normal text,
                                 * otherwise it breaks out of the attribute. Compare the
                                 * image_nesting_level handling in enter_span_callback(). */
                                if(r->image_nesting_level == 0)
                                    render_verbatim(r, text, size);
                                else
                                    render_html_escaped(r, text, size);
                                break;
        case MD_TEXT_ENTITY:    render_entity(r, text, size, render_html_escaped); break;
        default:                render_html_escaped(r, text, size); break;
    }

    return 0;
}

static void
debug_log_callback(const char* msg, void* _Nullable userdata)
{
    MD_HTML* r = html_from_user(userdata);
    if(r->flags & MD_HTML_FLAG_DEBUG)
        fprintf(stderr, "MD4C: %s\n", msg);
}

int
md_html(const MD_CHAR* _Nullable __counted_by_or_null(input_size) input, MD_SIZE input_size,
        void (*process_output)(const MD_CHAR* __counted_by(size), MD_SIZE size, void* _Nullable),
        void* _Nullable userdata, unsigned parser_flags, unsigned renderer_flags)
{
    MD_HTML render = { 0 };
    render.process_output = process_output;
    render.userdata = userdata;
    render.flags = renderer_flags;
    int i;

    MD_PARSER parser = {
        0,
        parser_flags,
        enter_block_callback,
        leave_block_callback,
        enter_span_callback,
        leave_span_callback,
        text_callback,
        debug_log_callback,
        NULL
    };

    /* Build map of characters which need escaping. */
    for(i = 0; i < 256; i++) {
        unsigned char ch = (unsigned char) i;

        if(strchr("\"&'<>", ch) != NULL)
            render.escape_map[i] |= NEED_HTML_ESC_FLAG;

        if(!ISALNUM(ch)  &&  strchr("~-_.+!*(),%#@?=;:/$", ch) == NULL)
            render.escape_map[i] |= NEED_URL_ESC_FLAG;
    }

    /* Consider skipping UTF-8 byte order mark (BOM). */
    MD_SIZE skip = 0;
    if(renderer_flags & MD_HTML_FLAG_SKIP_UTF8_BOM  &&  sizeof(MD_CHAR) == 1) {
        static const MD_CHAR bom[3] = { (char)0xef, (char)0xbb, (char)0xbf };
        if(input != NULL  &&  input_size >= sizeof(bom)  &&  memcmp(input, bom, sizeof(bom)) == 0)
            skip = sizeof(bom);
    }

    if(input == NULL)
        {
        void* __single user = user_from_html(&render);
        return md_parse(NULL, 0, &parser, user);
    }
    {
        _Slice(const MD_CHAR, body, input, skip, input_size - skip);
        void* __single user = user_from_html(&render);
        return md_parse(body, body_n, &parser, user);
    }
}
