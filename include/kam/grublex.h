#ifndef KAM_GRUBLEX_H
#define KAM_GRUBLEX_H

/* The words of a GRUB script: quotes, escapes, comments and $variables. */

#include "types.h"

#define KAM_LEX_ARGS 160u   /* words of one command */
#define KAM_LEX_TEXT 8192u  /* their bytes */

typedef struct kam_lex_file {
    const kam_u8 *p;
    kam_usize n;
    kam_usize at;
} kam_lex_file_t;

typedef struct kam_lex {
    kam_lex_file_t file;
    /* The value of a variable, "" when it is not set. */
    const char *(*var)(void *ctx, const char *name);
    void *ctx;
    const char *arg[KAM_LEX_ARGS];
    kam_u32 args;
    kam_usize used; /* of text */
    int plain;      /* no part of the last word was in quotes */
    int broken;     /* a command is too long */
    char text[KAM_LEX_TEXT];
} kam_lex_t;

/* Forget the words of the last command. */
void kam_lex_reset(kam_lex_t *x);

/* Go to the start of the next command. 0 = the end of the file. */
int kam_lex_command(kam_lex_t *x);

/* Append the next word of this command. 0 = the command ends. A variable
 * outside of quotes may give no word at all, or several. */
int kam_lex_word(kam_lex_t *x);

/* 1 = c can be in the name of a variable. */
int kam_lex_name(char c);

#endif
