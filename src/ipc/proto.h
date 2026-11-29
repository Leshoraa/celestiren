#ifndef PROGRESSIVE_IPC_PROTO_H
#define PROGRESSIVE_IPC_PROTO_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIPC_VERSION 1
#define PIPC_LINE_MAX 4096

enum {
	PIPC_T_FOCUS = 1u << 0,
	PIPC_T_MODE = 1u << 1,
	PIPC_T_KBLAYOUT = 1u << 2,
	PIPC_T_IMPACT = 1u << 3,
	PIPC_T_WINDOW = 1u << 4,
	PIPC_T_MONITOR = 1u << 5,
	PIPC_T_TAG = 1u << 6,
	PIPC_T_ROOTIMAGE = 1u << 7,
	PIPC_T_ALL = 0xff
};

static inline unsigned
pipc_topic_from_name(const char *s)
{
	if (!strcmp(s, "focus")) return PIPC_T_FOCUS;
	if (!strcmp(s, "mode")) return PIPC_T_MODE;
	if (!strcmp(s, "kblayout")) return PIPC_T_KBLAYOUT;
	if (!strcmp(s, "impact")) return PIPC_T_IMPACT;
	if (!strcmp(s, "window")) return PIPC_T_WINDOW;
	if (!strcmp(s, "monitor")) return PIPC_T_MONITOR;
	if (!strcmp(s, "tag")) return PIPC_T_TAG;
	if (!strcmp(s, "rootimage")) return PIPC_T_ROOTIMAGE;
	if (!strcmp(s, "all")) return PIPC_T_ALL;
	return 0;
}

/* Writes the socket path for the given display into buf */
static inline int
pipc_socket_path(char *buf, size_t len, const char *display)
{
	const char *env = getenv("PROGRESSIVE_SOCKET");
	const char *rt = getenv("XDG_RUNTIME_DIR");
	int n;

	if (env && *env && !display)
		n = snprintf(buf, len, "%s", env);
	else if (rt && *rt)
		n = snprintf(buf, len, "%s/progressive-%s.sock", rt,
			display && *display ? display : (getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "wayland-0"));
	else
		return -1;
	return (n < 0 || (size_t)n >= len || n >= 108) ? -1 : 0;
}

/* JSON string escaping: writes at most cap bytes including the NUL */
static inline void
pipc_json_escape(char *dst, size_t cap, const char *src)
{
	size_t o = 0;

	if (!cap)
		return;
	if (!src)
		src = "";
	for (; *src && o + 7 < cap; src++) {
		unsigned char ch = (unsigned char)*src;
		if (ch == '"' || ch == '\\') {
			dst[o++] = '\\';
			dst[o++] = (char)ch;
		} else if (ch == '\n') {
			dst[o++] = '\\'; dst[o++] = 'n';
		} else if (ch == '\r') {
			dst[o++] = '\\'; dst[o++] = 'r';
		} else if (ch == '\t') {
			dst[o++] = '\\'; dst[o++] = 't';
		} else if (ch < 0x20) {
			o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", ch);
		} else {
			dst[o++] = (char)ch;
		}
	}
	dst[o] = 0;
}

/* Appends the UTF-8 encoding of a code point; returns the new length */
static inline size_t
pipc_put_utf8(char *out, size_t o, size_t cap, unsigned cp)
{
	if (cp < 0x80 && o + 1 < cap) {
		out[o++] = (char)cp;
	} else if (cp < 0x800 && o + 2 < cap) {
		out[o++] = (char)(0xc0 | (cp >> 6));
		out[o++] = (char)(0x80 | (cp & 0x3f));
	} else if (cp >= 0x800 && o + 3 < cap) {
		out[o++] = (char)(0xe0 | (cp >> 12));
		out[o++] = (char)(0x80 | ((cp >> 6) & 0x3f));
		out[o++] = (char)(0x80 | (cp & 0x3f));
	}
	return o;
}

static inline int
pipc_json_get(const char *json, const char *key, char *out, size_t cap)
{
	char pat[96];
	const char *p;
	size_t o = 0;

	if (!cap)
		return 0;
	out[0] = 0;
	if (!json || !key || snprintf(pat, sizeof(pat), "\"%s\":", key) >= (int)sizeof(pat))
		return 0;
	if (!(p = strstr(json, pat)))
		return 0;
	p += strlen(pat);
	while (*p == ' ')
		p++;
	if (*p == '"') {
		for (p++; *p && *p != '"' && o + 1 < cap; p++) {
			if (*p != '\\' || !p[1]) {
				out[o++] = *p;
				continue;
			}
			p++;
			switch (*p) {
			case 'n': out[o++] = '\n'; break;
			case 't': out[o++] = '\t'; break;
			case 'r': out[o++] = '\r'; break;
			case 'b': out[o++] = '\b'; break;
			case 'f': out[o++] = '\f'; break;
			case 'u': {
				char hex[5] = { 0 };
				unsigned cp;

				if (p[1] && p[2] && p[3] && p[4]) {
					memcpy(hex, p + 1, 4);
					cp = (unsigned)strtoul(hex, NULL, 16);
					o = pipc_put_utf8(out, o, cap, cp);
					p += 4;
				}
				break;
			}
			default: out[o++] = *p; break;
			}
		}
	} else if (!strncmp(p, "null", 4)) {
		/* empty value */
	} else {
		while (*p && *p != ',' && *p != '}' && *p != ' ' && o + 1 < cap)
			out[o++] = *p++;
	}
	out[o] = 0;
	return 1;
}

#endif
