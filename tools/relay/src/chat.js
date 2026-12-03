// (part chat13) The players' chat of a session (PROTOCOL.md section 20): the line's cleaning, its caps and the mask of the
// GRAVE words. Pure functions (no network, no storage): match.js (Match.onChat) uses them; the word list comes from the
// backend (backend.js getChatFilter: the nick filter's "severe" words, which the owner edits in the panel).
//
// Owner's decisions (TAREA_chat13.md, 2026-12-02): 100 characters, 1 line a second, at most 5 every 10 s, everything through
// the Worker; the excess is dropped with a "wait" answer and NEVER disconnects anyone; only the grave words are covered
// with *** (the common swear words pass); no chat is kept, except the last lines of each player for the report of that
// player (deleted with the session).

export const CHAT_LIMITS = Object.freeze({
    MAX_CHARS: 100,          // characters (code points) of one line
    MIN_GAP_MS: 1000,        // 1 line a second ...
    BURST_N: 5,              // ... and at most 5 ...
    BURST_WINDOW_MS: 10_000, // ... every 10 s, per place
    MSG_MAX_BYTES: 1024,     // the whole incoming message (100 characters of 4 UTF-8 bytes, escaped, fit)
    QUIET_AFTER: 30,         // past this many chat messages in 10 s from one socket (only a modified client: the game sends
                             // 1 a second at most) the excess gets no answer either (the answers are free, but useless)
    LOG_LINES: 10,           // lines kept per account for a report of it (storage "chat:<account>", deleted with the session)
    REPORT_LINES: 5,         // lines attached to a report (the newest the reporter could see)
    REPORT_MAX_AGE_MS: 30 * 60_000, // and none older than 30 min
});
export const CHAT_CHANNELS = Object.freeze(["all", "team"]);

// The line as it is passed on: no control characters (C0, DEL, C1), no bidirectional overrides / isolates or zero-width
// characters (a line could otherwise reorder what the next lines look like), no lone surrogates, runs of spaces as one,
// no spaces at either end. null = nothing left or too long (more than MAX_CHARS characters after cleaning).
const STRIP_RE = /[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁠-⁩﻿￹-￻]/g;
export function cleanLine(text) {
    if (typeof text !== "string") return null;
    let s = text.replace(STRIP_RE, " ");
    s = s.replace(/[\ud800-\udbff](?![\udc00-\udfff])|(?<![\ud800-\udbff])[\udc00-\udfff]/g, ""); // lone surrogates
    s = s.replace(/\s+/gu, " ").trim();
    if (!s) return null;
    if ([...s].length > CHAT_LIMITS.MAX_CHARS) return null;
    return s;
}

// ---------- the mask of the grave words ----------
// The nick filter's normalisation (bto-back tt-nick-filter.service.ts), applied to ONE WORD of the line at a time: a nick is
// one word, a line is many, and matching across the spaces would cover innocent pairs of words (TAREA_chat13.md). Per word:
// accents off (NFD), lower case, the disguise numbers and symbols to letters (0 o, 1 i or l, 3 e, 4 a, 5 s, 6 g, 7 t, 8 b,
// 9 g, @ a, $ s, ! i, | l, + t), anything else dropped (so "n.i.g" is one word "nig"); also a variant with the numbers
// dropped. A grave word matches ANYWHERE inside such a word (as with nicks: a root covers its plurals and compounds), with
// repeated letters ("niiig"). Besides, a run of 3 or more one-letter words ("n i g g ...") is read joined. A matching word
// (or run) becomes "***". The common swear words (the "moderate" list) are never covered.
const LEET = { 0: "o", 3: "e", 4: "a", 5: "s", 6: "g", 7: "t", 8: "b", 9: "g", "@": "a", $: "s", "!": "i", "|": "l", "+": "t" };
function deLeet(s, one) {
    return s.replace(/[^a-z]/g, (ch) => (ch === "1" ? one : (LEET[ch] ?? "")));
}
function baseOf(word) {
    return word.normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase().replace(/ß/g, "ss").replace(/æ/g, "ae").replace(/ø/g, "o");
}
export function wordVariants(word) {
    const b = baseOf(word);
    return [...new Set([deLeet(b, "i"), deLeet(b, "l"), b.replace(/[^a-z]/g, "")])].filter((v) => v.length > 0);
}
// "nigger" -> /n+i+g{2,}e+r+/ (the backend's wordPattern)
export function wordPattern(word) {
    let out = "";
    for (let i = 0; i < word.length;) {
        let j = i;
        while (j < word.length && word[j] === word[i]) j++;
        out += j - i === 1 ? `${word[i]}+` : `${word[i]}{${j - i},}`;
        i = j;
    }
    return out;
}
// The backend's list (words of 3..32 letters a-z) -> one RegExp per word. Anything else in it is ignored (never reaches a
// RegExp). At most 5000 words (the panel's own cap).
export function compileSevere(words) {
    const out = [];
    if (!Array.isArray(words)) return out;
    for (const w of new Set(words)) {
        if (typeof w !== "string" || !/^[a-z]{3,32}$/.test(w)) continue;
        out.push(new RegExp(wordPattern(w)));
        if (out.length >= 5000) break;
    }
    return out;
}
const grave = (res, word) => wordVariants(word).some((v) => res.some((re) => re.test(v)));

// -> {text, masked}: the line with each grave word (or run of single letters) as "***". `res` from compileSevere.
export function maskLine(text, res) {
    if (!res || !res.length) return { text, masked: 0 };
    const parts = text.split(" ");
    const group = parts.map((w, i) => (grave(res, w) ? i : -1)); // the masked word's group (one "***" per group)
    // runs of 3+ one-letter words (after the normalisation: "n", "1", "g."): the shortest piece of 3+ of them that reads
    // as a grave word is covered, not the whole run ("s l u r x y": the "y" stays)
    const single = parts.map((w) => wordVariants(w)[0]?.length === 1);
    for (let i = 0; i < parts.length;) {
        if (!single[i]) { i++; continue; }
        let j = i;
        while (j < parts.length && single[j]) j++;
        for (let a = i; a + 3 <= j; a++) {
            for (let b = a + 3; b <= j; b++) {
                if (!grave(res, parts.slice(a, b).join(""))) continue;
                for (let k = a; k < b; k++) group[k] = a;
                a = b - 1;
                break;
            }
        }
        i = j;
    }
    let masked = 0;
    const out = [];
    for (let i = 0; i < parts.length; i++) {
        if (group[i] < 0) { out.push(parts[i]); continue; }
        masked++;
        if (i > 0 && group[i - 1] === group[i]) continue;
        out.push("***");
    }
    return { text: out.join(" "), masked };
}

// The caps of one place: `st` = {at:[times of the accepted lines]} (kept in the socket's attachment). -> 0 accepted (and
// noted), or how long to wait (ms) before the next line would be accepted.
export function chatRate(st, now) {
    st.at = (Array.isArray(st.at) ? st.at : []).filter((t) => Number.isFinite(t) && now - t < CHAT_LIMITS.BURST_WINDOW_MS).slice(-CHAT_LIMITS.BURST_N);
    const last = st.at.length ? st.at[st.at.length - 1] : -Infinity;
    let wait = 0;
    if (now - last < CHAT_LIMITS.MIN_GAP_MS) wait = CHAT_LIMITS.MIN_GAP_MS - (now - last);
    if (st.at.length >= CHAT_LIMITS.BURST_N) wait = Math.max(wait, st.at[0] + CHAT_LIMITS.BURST_WINDOW_MS - now);
    if (wait > 0) return Math.ceil(wait);
    st.at.push(now);
    return 0;
}
