/* A small strict JSON reader (and string writer) for the shop client's answers (part T1, SHOP_CLIENT_RECON.md 3.2):
 * json_lite.c. The text is checked whole (RFC 8259: objects, arrays, strings with their escapes, numbers, true, false,
 * null; nothing after the value) and cut into tokens, with limits: the text's size, the number of tokens, the depth.
 * Tokens are reached by index, never by pointer, so a document is one allocation (JsonDoc.tok) that Json_Free gives
 * back; the text is not copied (it must live as long as the document). Any thread; no state; no game state.
 *
 *   JsonDoc d;
 *   if (Json_Parse(&d, body, len, 0, 0) == JSON_OK) {
 *       int items = Json_Get(&d, 0, "items"), i;
 *       for (i = 0; i < Json_Count(&d, items); i++) { int it = Json_At(&d, items, i); ... Json_String(&d, Json_Get(&d, it, "itemId"), id, sizeof id); }
 *       Json_Free(&d);
 *   }
 * Every getter takes -1 (a missing token) and answers "nothing" for it, so chains need no checks in between. */
#ifndef JSON_LITE_H
#define JSON_LITE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { JSON_NONE, JSON_OBJECT, JSON_ARRAY, JSON_STRING, JSON_NUMBER, JSON_TRUE, JSON_FALSE, JSON_NULL };
enum { JSON_OK = 0, JSON_ERR_SYNTAX = -1, JSON_ERR_DEPTH = -2, JSON_ERR_TOKENS = -3, JSON_ERR_SIZE = -4, JSON_ERR_MEMORY = -5 };

#define JSON_DEFAULT_MAX_TOKENS 65536
#define JSON_DEFAULT_MAX_DEPTH 32
#define JSON_MAX_TEXT (8u << 20) /* 8 MB: no answer of the shop comes near */

typedef struct {
    uint8_t type;
    int32_t start, end; /* in the text: a string's inside (no quotes), a number's digits, a container's brackets */
    int32_t count;      /* an object: its members (key + value pairs); an array: its elements */
    int32_t next;       /* the token after this one's whole subtree (its next sibling, when it has one) */
} JsonTok;

typedef struct {
    const char *text;
    size_t len;
    JsonTok *tok;
    int ntok;
    int error;      /* JSON_ERR_* of the last Json_Parse (0 = good) */
    size_t errorAt; /* where in the text */
} JsonDoc;

/* Parses `len` bytes of `text` (NUL not needed). maxTokens / maxDepth 0 = the defaults. JSON_OK: the root is token 0.
   Anything else: nothing allocated (Json_Free is still allowed). */
int Json_Parse(JsonDoc *d, const char *text, size_t len, int maxTokens, int maxDepth);
void Json_Free(JsonDoc *d);

int Json_Type(const JsonDoc *d, int t);               /* JSON_NONE for -1 */
int Json_Count(const JsonDoc *d, int t);              /* members of an object / elements of an array; 0 otherwise */
int Json_Get(const JsonDoc *d, int obj, const char *key); /* the value of `key` (first match), -1 if none / not an object */
int Json_At(const JsonDoc *d, int arr, int i);        /* element i of an array, -1 if none */
int Json_KeyAt(const JsonDoc *d, int obj, int i);     /* the key token of member i of an object (its value = Json_Next... below) */
int Json_ValueOfKey(const JsonDoc *d, int keyTok);    /* the value after a key token */
/* "a.b.3.c": members by name, array elements by number. -1 if any step is missing. */
int Json_Path(const JsonDoc *d, int t, const char *path);

/* A string's value, unescaped (\uXXXX and surrogate pairs to UTF-8; \u0000 refused), into out. 1 = it fit (and was a
   string); 0 otherwise (out = ""). */
int Json_String(const JsonDoc *d, int t, char *out, size_t size);
/* 1 when the token is a string equal to `s`. */
int Json_StrEq(const JsonDoc *d, int t, const char *s);
/* A whole number (no fraction / exponent, within int64). 1 = good. */
int Json_Int(const JsonDoc *d, int t, int64_t *out);
/* The number, or def when the token is not a number that fits. */
int64_t Json_IntOr(const JsonDoc *d, int t, int64_t def);
/* true / false: 1 / 0; def for anything else. */
int Json_Bool(const JsonDoc *d, int t, int def);

/* Writes `s` (UTF-8) as a JSON string WITH its quotes into out, control characters escaped. Returns the length
   written, or -1 when it does not fit (out = ""). For request bodies built with snprintf. */
int Json_Quote(char *out, size_t size, const char *s);

#ifdef __cplusplus
}
#endif
#endif
