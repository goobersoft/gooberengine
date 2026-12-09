/* The BBS: a place on the network to share carts and talk about them.
 *
 * One machine runs the server (gooberengine --bbs-server folder [port]); the
 * console calls it with the BBS command. The protocol is lines of text over
 * TCP, so `nc host 6464` can talk to a server by hand:
 *
 *   request    one line, at most BBS_LINE_MAX bytes, ending in \n. POST and PUT
 *              end with a byte count, and that many bytes follow the line.
 *   reply      "OK <len>\n" and len bytes, or "ERR <why>\n"
 *
 *   HELLO 1 <handle>       first: the protocol version and who you are (again to change it)
 *                          -> the BBS's name on the first line, its welcome after
 *   BOARDS                 -> a line a board: name \t posts \t newest post's time \t about
 *   LIST <board>           -> a line a post, newest first: id \t time \t author \t subject
 *   READ <board> <id>      -> author \t time \t subject, a newline, then the text
 *   POST <board> <len>     the body is the subject, a newline, the text -> the new id
 *   FILES                  -> a line a cart: name \t bytes \t time \t uploader \t
 *                             title \t author \t version \t downloads
 *   GET <name>             -> the cart's .zip
 *   PUT <name> <len>       the body is a .zip of a cart; replaces your own upload of
 *                          that name, refused if someone else's has it
 *   BYE
 *
 * Times are seconds since 1970 (UTC). Text is printable ASCII: anything else
 * is turned into '?' on the way in, so the console's font can show it all.
 * Handles are not passwords: anyone can call themselves anything, and owning
 * an upload is only owning the handle. */
#ifndef GE_BBS_H
#define GE_BBS_H

#define BBS_PROTO 1
#define BBS_PORT 6464
#define BBS_LINE_MAX 512
#define BBS_HANDLE_MAX 16          /* letters, digits, - and _ */
#define BBS_SUBJECT_MAX 60
#define BBS_POST_MAX 4000          /* bytes of text in a post */
#define BBS_UPLOAD_MAX (4u << 20)  /* a server's default cap on an uploaded cart's .zip */
#define BBS_NAME_MAX 40            /* a cart's name on the server */

int bbs_server_main(const char *dir, int port);   /* bbs_server.c: runs until killed; returns an exit code */
bool bbs_handle_ok(const char *h);
void bbs_clean_text(char *s, bool newlines);      /* anything not printable (or a newline, if allowed) -> '?' */

/* ---- sockets: the same calls on Linux and Windows; none in the browser ---- */
#if defined(__EMSCRIPTEN__)
#define BBS_NO_SOCKETS 1
#elif defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET bbs_sock;
#define BBS_BAD_SOCK INVALID_SOCKET
#define bbs_sock_close closesocket
#define bbs_sock_err() WSAGetLastError()
#define BBS_E_AGAIN(e) ((e) == WSAEWOULDBLOCK)
#define BBS_E_INPROGRESS(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
static inline void bbs_nonblock(bbs_sock s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
static inline void bbs_sock_init(void) { static int done; if (!done) { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); done = 1; } }
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
typedef int bbs_sock;
#define BBS_BAD_SOCK (-1)
#define bbs_sock_close close
#define bbs_sock_err() errno
#define BBS_E_AGAIN(e) ((e) == EAGAIN || (e) == EWOULDBLOCK || (e) == EINTR)
#define BBS_E_INPROGRESS(e) ((e) == EINPROGRESS)
static inline void bbs_nonblock(bbs_sock s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
static inline void bbs_sock_init(void) { signal(SIGPIPE, SIG_IGN); }   /* a caller hanging up mid-reply isn't fatal */
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#endif
