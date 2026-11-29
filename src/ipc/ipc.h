/* PIPC/1 server */
#ifndef PROGRESSIVE_IPC_H
#define PROGRESSIVE_IPC_H

#include <stdbool.h>
#include <stddef.h>
#include "proto.h"

struct IpcClient;

#define IPC_MAX_CLIENTS 16
#define IPC_OUT_MAX 65536

typedef struct IpcClient {
	int fd;
	unsigned topics;           /* non-zero once the client sent `watch` */
	char buf[PIPC_LINE_MAX];
	size_t len;
	bool overflow;             /* discarding an over-long line */
	void *src;                 /* owned by the compositor (event source) */
} IpcClient;

typedef struct IpcServer IpcServer;
/* Fill `out` with one JSON response line (without the newline) */
typedef void (*IpcHandler)(void *ud, char *line, char *out, size_t outlen);
/* Called right after a client subscribed with `watch` */
typedef bool (*IpcWatchInit)(void *ud, struct IpcClient *c, unsigned topics);

struct IpcServer {
	int listen_fd;
	char path[128];
	IpcClient *clients[IPC_MAX_CLIENTS];
	IpcHandler handle;
	IpcWatchInit on_watch;     /* optional */
	void *ud;
	char out[IPC_OUT_MAX];
};

/* Creates, binds and listens */
int ipc_open(IpcServer *s, const char *path, IpcHandler handle, void *ud);
void ipc_close(IpcServer *s);
/* Accepts one pending connection (NULL if none or refused) */
IpcClient *ipc_accept(IpcServer *s);
/* Sends one JSON line to a client */
bool ipc_client_send(IpcClient *c, const char *json);
/* Reads and executes complete lines */
bool ipc_client_read(IpcServer *s, IpcClient *c);
/* Closes and frees a client */
void ipc_client_close(IpcServer *s, IpcClient *c);
/* Sends one event line to every client watching `topic` */
void ipc_broadcast(IpcServer *s, unsigned topic, const char *json, void (*drop)(IpcClient *));

#endif
