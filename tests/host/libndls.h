/*
 * Host stand-in for Ndless's <libndls.h>, for the editor test harness
 * (tests/editor_host.c), which defines every function declared here: the
 * keyboard is a script, time passes only in msleep(), the screen is a buffer
 * and nl_exec() runs a host program.
 */
#ifndef HOST_LIBNDLS_H_INCLUDED
#define HOST_LIBNDLS_H_INCLUDED

#include <keys.h>

typedef int BOOL;
#define TRUE 1
#define FALSE 0

int host_key_down(t_key key);
#define isKeyPressed(k) host_key_down(k)
BOOL any_key_pressed(void);

void msleep(unsigned ms);
void idle(void);

typedef enum { SCR_TYPE_INVALID = -1, SCR_320x240_565 = 1 } scr_type_t;
int lcd_init(scr_type_t type);
void lcd_blit(void *buffer, scr_type_t type);

int nl_exec(const char *prg, int argsn, char *args[]);

#endif /* HOST_LIBNDLS_H_INCLUDED */
