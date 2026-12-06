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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "safec.h"
#include "md4c-html.h"
#include "cmdline.h"



/* Options chosen on the command line. It lives in main() and the cmdline
 * callback fills it in through the userdata pointer. */
struct options {
    unsigned parser_flags;
    unsigned renderer_flags;
    int want_fullhtml;
    int want_xhtml;
    int want_stat;
    int want_replay_fuzz;

    char* _Owned _Nullable __null_terminated html_title;
    char* _Owned _Nullable __null_terminated css_path;
    char* _Owned _Nullable __null_terminated input_path;
    char* _Owned _Nullable __null_terminated output_path;
};

/* cmdline_read() hands the callback the userdata back as a void*; main()
 * passes only this struct, so these two one-line casts are the whole bridge. */
__unsafe static void* options_to_user(struct options* o) { return o; }
/* A copy of an option argument, which cmdline_read() lends only for the call. */
static char* _Owned _Nullable __null_terminated
str_dup(const char* _Nullable s)
{
    char* _Owned _Nullable __null_terminated copy;

    if(s == NULL)
        return NULL;
    copy = strdup(s);
    if(copy == NULL) {
        fprintf(stderr, "strdup() failed.\n");
        exit(EXIT_FAILURE);
    }
    return copy;
}

__unsafe static struct options* options_from_user(void* _Nullable user)
{
    if(user == NULL) __builtin_trap();
    return user;
}


/*********************************
 ***  Simple grow-able buffer  ***
 *********************************/

/* We render to a memory buffer instead of directly outputting the rendered
 * documents, as this allows using this utility for evaluating performance
 * of MD4C (--stat option). This allows us to measure just time of the parser,
 * without the I/O.
 */

struct membuffer {
    size_t asize;
    char* _Owned _Nullable __counted_by(asize) data;
    size_t size;
};

static void
membuf_init(struct membuffer* buf, MD_SIZE new_asize)
{
    char* _Owned _Nullable p = malloc(new_asize);
    if(p == NULL) {
        fprintf(stderr, "membuf_init: malloc() failed.\n");
        exit(EXIT_FAILURE);
    }
    free(_Take(buf->data));
    buf->size = 0;
    _Set(buf->data, buf->asize, p, new_asize);
}

static void
membuf_fini(struct membuffer* _Empties buf)
{
    free(_Take(buf->data));
    buf->size = 0;
}

/* Out of line: the append path is per output chunk, growth is rare. */
static __attribute__((noinline)) void
membuf_grow(struct membuffer* buf, size_t new_asize)
{
    char* _Owned _Nullable p = realloc(_Take(buf->data), new_asize);
    if(p == NULL) {
        fprintf(stderr, "membuf_grow: realloc() failed.\n");
        exit(EXIT_FAILURE);
    }
    _Set(buf->data, buf->asize, p, new_asize);
}

static void
membuf_append(struct membuffer* buf, const char* __counted_by(size) data, MD_SIZE size)
{
    if(size > (size_t)-1 - buf->size) {
        fprintf(stderr, "membuf_append: size overflow.\n");
        exit(EXIT_FAILURE);
    }
    if(buf->asize < buf->size + size) {
        size_t new_asize = buf->size + buf->size / 2 + size;
        if(new_asize < buf->size + size)
            new_asize = buf->size + size;
        membuf_grow(buf, new_asize);
    }
    if(buf->data == NULL)
        return;
    _Slice(char, dst, buf->data, buf->size, size);
    memcpy(dst, data, dst_n);
    buf->size += size;
}


/**********************
 ***  Main program  ***
 **********************/

/* md_html() hands back the userdata given to it: always a struct membuffer. */
__unsafe static void* membuf_to_user(struct membuffer* buf) { return buf; }
__unsafe static struct membuffer* membuf_from_user(void* _Nullable user)
{
    if(user == NULL) __builtin_trap();
    return user;
}

static void
process_output(const MD_CHAR* __counted_by(size) text, MD_SIZE size, void* _Nullable userdata)
{
    membuf_append(membuf_from_user(userdata), text, size);
}

static int
process_file(const struct options* opts, const char* in_path, FILE* in, FILE* out)
{
    size_t n;
    struct membuffer buf_in = {0};
    struct membuffer buf_out = {0};
    int ret = -1;
    clock_t t0, t1;
    unsigned p_flags = opts->parser_flags;
    unsigned r_flags = opts->renderer_flags;

    membuf_init(&buf_in, 32 * 1024);

    /* Read the input file into a buffer. */
    while(1) {
        if(buf_in.size >= buf_in.asize)
            membuf_grow(&buf_in, buf_in.asize + buf_in.asize / 2);
        if(buf_in.data == NULL)
            break;

        _Slice(char, room, buf_in.data, buf_in.size, buf_in.asize - buf_in.size);
        n = fread(room, 1, room_n, in);
        if(n == 0)
            break;
        buf_in.size += n;
    }

    /* Input size is good estimation of output size. Add some more reserve to
     * deal with the HTML header/footer and tags. */
    membuf_init(&buf_out, (MD_SIZE)(buf_in.size + buf_in.size/8 + 64));

    /* Special mode for reproducing a test case found with a fuzzing tool.
     * We assume file the same file format as produced by the fuzzer implemented
     * in test/fuzzers/fuzz-mdhtml.c. */
    if(opts->want_replay_fuzz) {
        if(buf_in.size < 2 * sizeof(unsigned)  ||  buf_in.data == NULL) {
            fprintf(stderr, "File %s isn't valid fuzz test case.\n", in_path);
            ret = -1;
            goto out;
        }

        /* Override parser and renderer flags with those from the test case. */
        memcpy(&p_flags, buf_in.data, sizeof(unsigned));
        memcpy(&r_flags, buf_in.data + sizeof(unsigned), sizeof(unsigned));
        r_flags |= MD_HTML_FLAG_DEBUG;

        /* And get rid of them from the text input to the parser. */
        memmove(buf_in.data, buf_in.data + 2 * sizeof(unsigned),
                    buf_in.size - 2 * sizeof(unsigned));
        buf_in.size -= 2 * sizeof(unsigned);
    }

    /* Parse the document. This shall call our callbacks provided via the
     * md_renderer_t structure. */
    t0 = clock();

    if(buf_in.data != NULL) {
        _Slice(char, text, buf_in.data, 0, buf_in.size);
        ret = md_html(text, (MD_SIZE)text_n, process_output,
                    membuf_to_user(&buf_out), p_flags, r_flags);
    }

    t1 = clock();
    if(ret != 0) {
        fprintf(stderr, "Parsing failed.\n");
        goto out;
    }

    /* Write down the document in the HTML format. */
    if(opts->want_fullhtml) {
        if(opts->want_xhtml) {
            fprintf(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
            fprintf(out, "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" "
                            "\"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n");
            fprintf(out, "<html xmlns=\"http://www.w3.org/1999/xhtml\">\n");
        } else {
            fprintf(out, "<!DOCTYPE html>\n");
            fprintf(out, "<html>\n");
        }
        fprintf(out, "<head>\n");
        const char* __null_terminated _Nullable html_title = opts->html_title;
        fprintf(out, "<title>%s</title>\n", html_title != NULL ? html_title : "");
        fprintf(out, "<meta name=\"generator\" content=\"md2html\"%s>\n", opts->want_xhtml ? " /" : "");
#if !defined MD4C_USE_ASCII && !defined MD4C_USE_UTF16
        fprintf(out, "<meta charset=\"UTF-8\"%s>\n", opts->want_xhtml ? " /" : "");
#endif
        const char* __null_terminated _Nullable css_path = opts->css_path;
        if(css_path != NULL) {
            fprintf(out, "<link rel=\"stylesheet\" href=\"%s\"%s>\n", css_path, opts->want_xhtml ? " /" : "");
        }
        fprintf(out, "</head>\n");
        fprintf(out, "<body>\n");
    }

    if(buf_out.data != NULL) {
        _Slice(char, html, buf_out.data, 0, buf_out.size);
        fwrite(html, 1, html_n, out);
    }

    if(opts->want_fullhtml) {
        fprintf(out, "</body>\n");
        fprintf(out, "</html>\n");
    }

    if(opts->want_stat) {
        if(t0 != (clock_t)-1  &&  t1 != (clock_t)-1) {
            double elapsed = (double)(t1 - t0) / CLOCKS_PER_SEC;
            if (elapsed < 1)
                fprintf(stderr, "Time spent on parsing: %7.2f ms.\n", elapsed*1e3);
            else
                fprintf(stderr, "Time spent on parsing: %6.3f s.\n", elapsed);
        }
    }

    /* Success if we have reached here. */
    ret = 0;

out:
    membuf_fini(&buf_in);
    membuf_fini(&buf_out);

    return ret;
}


static const CMDLINE_OPTION cmdline_options[] = {
    { 'o', "output",                        'o', CMDLINE_OPTFLAG_REQUIREDARG },
    { 'f', "full-html",                     'f', 0 },
    { 'x', "xhtml",                         'x', 0 },
    { 's', "stat",                          's', 0 },
    { 'h', "help",                          'h', 0 },
    { 'v', "version",                       'v', 0 },

    {  0,  "html-title",                    '1', CMDLINE_OPTFLAG_REQUIREDARG },
    {  0,  "html-css",                      '2', CMDLINE_OPTFLAG_REQUIREDARG },

    {  0,  "commonmark",                    'c', 0 },
    {  0,  "github",                        'g', 0 },
    {  0,  "gfm",                           'g', 0 },

    {  0,  "fadmonitions",                  'D', 0 },
    {  0,  "fcollapse-whitespace",          'W', 0 },
    {  0,  "ffootnotes",                    'N', 0 },
    {  0,  "fhard-soft-breaks",             'B', 0 },
    {  0,  "fhighlight",                    'M', 0 },
    {  0,  "finsert",                       'C', 0 },
    {  0,  "flatex-math",                   'L', 0 },
    {  0,  "fpermissive-atx-headers",       'A', 0 },
    {  0,  "fpermissive-autolinks",         'V', 0 },
    {  0,  "fpermissive-email-autolinks",   '@', 0 },
    {  0,  "fpermissive-url-autolinks",     'U', 0 },
    {  0,  "fpermissive-www-autolinks",     '.', 0 },
    {  0,  "fpreserve-blank-lines",         'Y', 0 },
    {  0,  "fspoilers",                     'P', 0 },
    {  0,  "fstrikethrough",                'S', 0 },
    {  0,  "fsubscripts",                   '~', 0 },
    {  0,  "fsuperscripts",                 '^', 0 },
    {  0,  "ftables",                       'T', 0 },
    {  0,  "ftasklists",                    'X', 0 },
    {  0,  "funderline",                    '_', 0 },
    {  0,  "fverbatim-entities",            'E', 0 },
    {  0,  "fwiki-links",                   'K', 0 },

    {  0,  "fno-html-blocks",               'F', 0 },
    {  0,  "fno-html-spans",                'G', 0 },
    {  0,  "fno-html",                      'H', 0 },
    {  0,  "fno-indented-code",             'I', 0 },

    /* Undocumented option for replaying test cases from fuzzers. */
    {  0,  "replay-fuzz",                   'r', 0 },

    {  0,  NULL,                             0,  0 }
};

/* The trailing record with id 0 is not counted. */
#define CMDLINE_OPTIONS_COUNT   (sizeof(cmdline_options) / sizeof(cmdline_options[0]) - 1)

static void
usage(void)
{
    printf(
        "Usage: md2html [OPTION]... [FILE]\n"
        "Convert input FILE (or standard input) in Markdown format to HTML.\n"
        "\n"
        "General options:\n"
        "  -o  --output=FILE    Output file (default is standard output)\n"
        "  -f, --full-html      Generate full HTML document, including header\n"
        "  -x, --xhtml          Generate XHTML instead of HTML\n"
        "  -s, --stat           Measure time of input parsing\n"
        "  -h, --help           Display this help and exit\n"
        "  -v, --version        Display version and exit\n"
        "\n"
        "Markdown dialect options:\n"
        "(note these are equivalent to some combinations of the flags below)\n"
        "      --commonmark     CommonMark (this is default)\n"
        "      --gfm            Github Flavored Markdown\n"
        "      --github         Same as --gfm\n"
        "\n"
        "Markdown extension options:\n"
        "      --fadmonitions   Enable admonitions\n"
        "      --fcollapse-whitespace\n"
        "                       Collapse non-trivial whitespace\n"
        "      --ffootnotes     Enable footnote references ([^label])\n"
        "      --fhard-soft-breaks\n"
        "                       Force all soft breaks to act as hard breaks\n"
        "      --fhighlight     Enable highlight spans (==text==)\n"
        "      --finsert        Enable insert spans (++text++)\n"
        "      --flatex-math    Enable LaTeX style mathematics spans\n"
        "      --fpermissive-atx-headers\n"
        "                       Allow ATX headers without delimiting space\n"
        "      --fpermissive-email-autolinks  \n"
        "                       Allow e-mail autolinks without '<', '>' and 'mailto:'\n"
        "      --fpermissive-url-autolinks\n"
        "                       Allow URL autolinks without '<', '>'\n"
        "      --fpermissive-www-autolinks\n"
        "                       Allow WWW autolinks without any scheme (e.g. 'www.example.com')\n"
        "      --fpermissive-autolinks\n"
        "                       Same as --fpermissive-email-autolinks --fpermissive-url-autolinks\n"
        "                       --fpermissive-www-autolinks\n"
        "      --fpreserve-blank-lines\n"
        "                       Render extra blank lines between blocks as <br>\n"
        "      --fspoilers      Enable spoiler spans (||hidden text||)\n"
        "      --fstrikethrough Enable strike-through spans (~~text~~)\n"
        "      --fsubscripts    Enable subscript spans (~text~)\n"
        "      --fsuperscripts  Enable superscript spans (^text^)\n"
        "      --ftables        Enable tables\n"
        "      --ftasklists     Enable task lists\n"
        "      --funderline     Enable underline spans\n"
        "      --fwiki-links    Enable wiki links\n"
        "\n"
        "Markdown suppression options:\n"
        "      --fno-html-blocks\n"
        "                       Disable raw HTML blocks\n"
        "      --fno-html-spans\n"
        "                       Disable raw HTML spans\n"
        "      --fno-html       Same as --fno-html-blocks --fno-html-spans\n"
        "      --fno-indented-code\n"
        "                       Disable indented code blocks\n"
        "\n"
        "HTML generator options:\n"
        "      --fverbatim-entities\n"
        "                       Do not translate entities\n"
        "      --html-title=TITLE Sets the title of the document\n"
        "      --html-css=URL   In full HTML or XHTML mode add a css link\n"
        "\n"
    );
}

static void
version(void)
{
    printf("%d.%d.%d\n", MD_VERSION_MAJOR, MD_VERSION_MINOR, MD_VERSION_RELEASE);
}

static int
cmdline_callback(int opt, const char* _Nullable value, void* _Nullable data)
{
    struct options* o = options_from_user(data);

    switch(opt) {
        case 0:
            if(o->input_path != NULL) {
                fprintf(stderr, "Too many arguments. Only one input file can be specified.\n");
                fprintf(stderr, "Use --help for more info.\n");
                exit(EXIT_FAILURE);
            }
            o->input_path = str_dup(value);
            break;

        case 'o':   free(_Take(o->output_path));
            o->output_path = str_dup(value); break;
        case 'f':   o->want_fullhtml = 1; break;
        case 'x':   o->want_xhtml = 1; o->renderer_flags |= MD_HTML_FLAG_XHTML; break;
        case 's':   o->want_stat = 1; break;
        case 'r':   o->want_replay_fuzz = 1; break;
        case 'h':   usage(); exit(EXIT_SUCCESS); break;
        case 'v':   version(); exit(EXIT_SUCCESS); break;

        case '1':   free(_Take(o->html_title));
            o->html_title = str_dup(value); break;
        case '2':   free(_Take(o->css_path));
            o->css_path = str_dup(value); break;

        case 'c':   o->parser_flags |= MD_DIALECT_COMMONMARK; break;
        case 'g':   o->parser_flags |= MD_DIALECT_GITHUB; break;

        case 'D':   o->parser_flags |= MD_FLAG_ADMONITIONS; break;
        case 'E':   o->renderer_flags |= MD_HTML_FLAG_VERBATIM_ENTITIES; break;
        case 'M':   o->parser_flags |= MD_FLAG_HIGHLIGHT; break;
        case 'C':   o->parser_flags |= MD_FLAG_INSERT; break;
        case 'A':   o->parser_flags |= MD_FLAG_PERMISSIVEATXHEADERS; break;
        case 'I':   o->parser_flags |= MD_FLAG_NOINDENTEDCODEBLOCKS; break;
        case 'F':   o->parser_flags |= MD_FLAG_NOHTMLBLOCKS; break;
        case 'G':   o->parser_flags |= MD_FLAG_NOHTMLSPANS; break;
        case 'H':   o->parser_flags |= MD_FLAG_NOHTML; break;
        case 'W':   o->parser_flags |= MD_FLAG_COLLAPSEWHITESPACE; break;
        case 'U':   o->parser_flags |= MD_FLAG_PERMISSIVEURLAUTOLINKS; break;
        case '.':   o->parser_flags |= MD_FLAG_PERMISSIVEWWWAUTOLINKS; break;
        case '@':   o->parser_flags |= MD_FLAG_PERMISSIVEEMAILAUTOLINKS; break;
        case 'V':   o->parser_flags |= MD_FLAG_PERMISSIVEAUTOLINKS; break;
        case 'T':   o->parser_flags |= MD_FLAG_TABLES; break;
        case 'P':   o->parser_flags |= MD_FLAG_SPOILERS; break;
        case 'S':   o->parser_flags |= MD_FLAG_STRIKETHROUGH; break;
        case '^':   o->parser_flags |= MD_FLAG_SUPERSCRIPTS; break;
        case '~':   o->parser_flags |= MD_FLAG_SUBSCRIPTS; break;
        case 'L':   o->parser_flags |= MD_FLAG_LATEXMATHSPANS; break;
        case 'K':   o->parser_flags |= MD_FLAG_WIKILINKS; break;
        case 'X':   o->parser_flags |= MD_FLAG_TASKLISTS; break;
        case '_':   o->parser_flags |= MD_FLAG_UNDERLINE; break;
        case 'N':   o->parser_flags |= MD_FLAG_FOOTNOTES; break;
        case 'B':   o->parser_flags |= MD_FLAG_HARD_SOFT_BREAKS; break;
        case 'Y':   o->parser_flags |= MD_FLAG_PRESERVEBLANKLINES; break;

        default:
            fprintf(stderr, "Illegal option: %s\n", value != NULL ? value : "(null)");
            fprintf(stderr, "Use --help for more info.\n");
            exit(EXIT_FAILURE);
            break;
    }

    return 0;
}

int
main(int argc, const char* __null_terminated _Static const* __counted_by(argc) argv)
{
    FILE* _Owned _Nullable in = NULL;
    FILE* _Owned _Nullable out = NULL;
    int ret = 0;
    struct options opts = { 0 };
    const char* __null_terminated _Nullable input_path;
    const char* __null_terminated _Nullable output_path;

    opts.renderer_flags = MD_HTML_FLAG_DEBUG;
#ifndef MD4C_USE_ASCII
    opts.renderer_flags |= MD_HTML_FLAG_SKIP_UTF8_BOM;
#endif

    if(cmdline_read(cmdline_options, CMDLINE_OPTIONS_COUNT, argc, argv,
                    cmdline_callback, options_to_user(&opts)) != 0) {
        usage();
        exit(EXIT_FAILURE);
    }

    input_path = opts.input_path;
    output_path = opts.output_path;

    if(input_path != NULL && strcmp(input_path, "-") != 0) {
        in = fopen(input_path, "rb");
        if(in == NULL) {
            fprintf(stderr, "Cannot open %s.\n", input_path);
            exit(EXIT_FAILURE);
        }
    }
    if(output_path != NULL && strcmp(output_path, "-") != 0) {
        out = fopen(output_path, "wt");
        if(out == NULL) {
            fprintf(stderr, "Cannot open %s.\n", output_path);
            exit(EXIT_FAILURE);
        }
    }

    ret = process_file(&opts, (input_path != NULL) ? input_path : "<stdin>",
                       (in != NULL) ? in : stdin, (out != NULL) ? out : stdout);
    FILE* _Owned _Nullable in_done = _Take(in);
    FILE* _Owned _Nullable out_done = _Take(out);
    if(in_done != NULL)
        fclose(in_done);
    if(out_done != NULL)
        fclose(out_done);

    free(_Take(opts.input_path));
    free(_Take(opts.output_path));
    free(_Take(opts.html_title));
    free(_Take(opts.css_path));

    return ret;
}
