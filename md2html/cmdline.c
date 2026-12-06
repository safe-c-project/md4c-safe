/*
 * C Reusables
 * <https://github.com/mity/c-reusables>
 *
 * Copyright (c) 2017-2020 Martin Mitáš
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

#include "safec.h"
#include "cmdline.h"

#include <stdio.h>
#include <string.h>


#ifdef _WIN32
    #define snprintf    _snprintf
#endif


#define CMDLINE_AUXBUF_SIZE     32


/* The character at index k of s, or '\0' when k is past the end. */
static char
char_at(const char* s, size_t k)
{
    while(k > 0  &&  *s != '\0') {
        s++;
        k--;
    }
    return *s;
}

/* The suffix of s starting at index k, or the empty suffix when k is past
 * the end. */
static const char*
skip(const char* s, size_t k)
{
    while(k > 0  &&  *s != '\0') {
        s++;
        k--;
    }
    return s;
}

#define ARG(k)  argv[(k)]


static int
cmdline_handle_short_opt_group(const CMDLINE_OPTION* __counted_by(nopt) options, size_t nopt,
        const char* arggroup,
        int (*callback)(int /*optval*/, const char* _Nullable /*arg*/, void* _Nullable /*userdata*/),
        void* _Nullable userdata)
{
    const char* __null_terminated p;
    int ret = 0;

    for(p = arggroup; *p != '\0'; p++) {
        size_t oi;

        for(oi = 0; oi < nopt; oi++) {
            if(*p == options[oi].shortname)
                break;
        }

        if(oi < nopt  &&  !(options[oi].flags & CMDLINE_OPTFLAG_REQUIREDARG)) {
            ret = callback(options[oi].id, NULL, userdata);
        } else {
            /* Unknown option. */
            char badoptname[3];
            badoptname[0] = '-';
            badoptname[1] = *p;
            badoptname[2] = '\0';
            ret = callback((oi < nopt ? CMDLINE_OPTID_MISSINGARG : CMDLINE_OPTID_UNKNOWN),
                            badoptname, userdata);
        }

        if(ret != 0)
            break;
    }

    return ret;
}

int
cmdline_read(const CMDLINE_OPTION* __counted_by(nopt) options, size_t nopt,
        int argc, const char* _Nonnull __null_terminated _Static const* _Nonnull __counted_by(argc) argv,
        int (*callback)(int /*optval*/, const char* _Nullable /*arg*/, void* _Nullable /*userdata*/),
        void* _Nullable userdata)
{
    size_t oi;
    char auxbuf[CMDLINE_AUXBUF_SIZE+1];
    int fast_optarg_decision = 1;
    int after_doubledash = 0;
    int i = 1;
    int ret = 0;

    auxbuf[CMDLINE_AUXBUF_SIZE] = '\0';

    /* Check whether there is any CMDLINE_OPTFLAG_COMPILERLIKE option with
     * a name not starting with '-'. That would imply we can to check for
     * non-option arguments only after refusing all such options. */
    for(oi = 0; oi < nopt; oi++) {
        if((options[oi].flags & CMDLINE_OPTFLAG_COMPILERLIKE)  &&  options[oi].longname != NULL
                &&  options[oi].longname[0] != '-')
            fast_optarg_decision = 0;
    }

    while(i < argc) {
        if(after_doubledash  ||  strcmp(ARG(i), "-") == 0) {
            /* Non-option argument.
             * Standalone "-" usually means "read from stdin" or "write to
             * stdout" so treat it always as a non-option. */
            ret = callback(CMDLINE_OPTID_NONE, ARG(i), userdata);
        } else if(strcmp(ARG(i), "--") == 0) {
            /* End of options. All the remaining tokens are non-options
             * even if they start with a dash. */
            after_doubledash = 1;
        } else if(fast_optarg_decision  &&  char_at(ARG(i), 0) != '-') {
            /* Non-option argument. */
            ret = callback(CMDLINE_OPTID_NONE, ARG(i), userdata);
        } else {
            for(oi = 0; oi < nopt; oi++) {
                const CMDLINE_OPTION* opt = &options[oi];

                if((opt->flags & CMDLINE_OPTFLAG_COMPILERLIKE)  &&  opt->longname != NULL) {
                    size_t len = strlen(opt->longname);
                    if(strncmp(ARG(i), opt->longname, len) == 0) {
                        /* Compiler-like option. */
                        if(char_at(ARG(i), len) != '\0')
                            ret = callback(opt->id, skip(ARG(i), len), userdata);
                        else if(i+1 < argc)
                            ret = callback(opt->id, ARG(++i), userdata);
                        else
                            ret = callback(CMDLINE_OPTID_MISSINGARG, opt->longname, userdata);
                        break;
                    }
                } else if(opt->longname != NULL  &&  strncmp(ARG(i), "--", 2) == 0) {
                    size_t len = strlen(opt->longname);
                    if(strncmp(skip(ARG(i), 2), opt->longname, len) == 0) {
                        /* Regular long option. */
                        if(char_at(ARG(i), 2+len) == '\0') {
                            /* with no argument provided. */
                            if(!(opt->flags & CMDLINE_OPTFLAG_REQUIREDARG))
                                ret = callback(opt->id, NULL, userdata);
                            else
                                ret = callback(CMDLINE_OPTID_MISSINGARG, ARG(i), userdata);
                            break;
                        } else if(char_at(ARG(i), 2+len) == '=') {
                            /* with an argument provided. */
                            if(opt->flags & (CMDLINE_OPTFLAG_OPTIONALARG | CMDLINE_OPTFLAG_REQUIREDARG)) {
                                ret = callback(opt->id, skip(ARG(i), 2+len+1), userdata);
                            } else {
                                snprintf(auxbuf, CMDLINE_AUXBUF_SIZE, "--%s", opt->longname);
                                ret = callback(CMDLINE_OPTID_BOGUSARG, auxbuf, userdata);
                            }
                            break;
                        } else {
                            continue;
                        }
                    }
                } else if(opt->shortname != '\0'  &&  char_at(ARG(i), 0) == '-') {
                    if(char_at(ARG(i), 1) == opt->shortname) {
                        /* Regular short option. */
                        if(opt->flags & CMDLINE_OPTFLAG_REQUIREDARG) {
                            if(char_at(ARG(i), 2) != '\0')
                                ret = callback(opt->id, skip(ARG(i), 2), userdata);
                            else if(i+1 < argc)
                                ret = callback(opt->id, ARG(++i), userdata);
                            else
                                ret = callback(CMDLINE_OPTID_MISSINGARG, ARG(i), userdata);
                            break;
                        } else {
                            ret = callback(opt->id, NULL, userdata);

                            /* There might be more (argument-less) short options
                             * grouped together. */
                            if(ret == 0  &&  char_at(ARG(i), 2) != '\0')
                                ret = cmdline_handle_short_opt_group(options, nopt, skip(ARG(i), 2), callback, userdata);
                            break;
                        }
                    }
                }
            }

            if(oi == nopt) {  /* still not handled? */
                if(char_at(ARG(i), 0) != '-') {
                    /* Non-option argument. */
                    ret = callback(CMDLINE_OPTID_NONE, ARG(i), userdata);
                } else {
                    /* Unknown option. */
                    const char* badoptname = ARG(i);
                    int stripped = 0;

                    if(strncmp(badoptname, "--", 2) == 0) {
                        /* Strip any argument from the long option. */
                        size_t len = 0;
                        const char* q = badoptname;
                        while(*q != '\0'  &&  *q != '=') {
                            q++;
                            len++;
                        }
                        if(*q == '=') {
                            const char* src = badoptname;
                            size_t k;
                            if(len > CMDLINE_AUXBUF_SIZE)
                                len = CMDLINE_AUXBUF_SIZE;
                            for(k = 0; k < len; k++, src++)
                                auxbuf[k] = *src;
                            auxbuf[len] = '\0';
                            stripped = 1;
                        }
                    }

                    if(stripped)
                        ret = callback(CMDLINE_OPTID_UNKNOWN, auxbuf, userdata);
                    else
                        ret = callback(CMDLINE_OPTID_UNKNOWN, badoptname, userdata);
                }
            }
        }

        if(ret != 0)
            return ret;
        i++;
    }

    return ret;
}
