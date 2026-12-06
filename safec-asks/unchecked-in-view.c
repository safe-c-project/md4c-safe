/* md4c site: src/md4c.h MD_ATTRIBUTE: substr_types/substr_offsets have an implicit count
 * (no bound field), so they are _Unchecked inside a _View next to a counted_by_or_null text.
 * Happens: error: a '_View' holds borrows and numbers; a pointer here has no mark and does not
 * point to a pointer   (the pointer HAS a mark, _Unchecked; the message is misleading)
 * Same for _Static in a _View. Inside a _View only unmarked (borrow) pointers are accepted, but md4c.h
 * has doc rules.md section 4 saying _Unchecked is an allowed field pointer. Expected: accept _Unchecked in a _View, or say so in the message.
 * Cmd: clang -fsafe-c -c unchecked-in-view.c -o /dev/null */
struct _View attr {
    const char *_Nullable __counted_by_or_null(size) text;
    unsigned size;
    const int *_Unchecked substr_types;
};
int f(struct attr a) { return a.size; }
