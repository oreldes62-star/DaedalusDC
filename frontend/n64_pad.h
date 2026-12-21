/* Buttons: what each Dreamcast button does on the N64 pad. */
#ifndef N64_PAD_H
#define N64_PAD_H

enum { ACT_NONE, ACT_A, ACT_B, ACT_Z, ACT_L, ACT_R, ACT_START,
       ACT_CUP, ACT_CDOWN, ACT_CLEFT, ACT_CRIGHT,
       ACT_DUP, ACT_DDOWN, ACT_DLEFT, ACT_DRIGHT,
       ACT_SWAP,            /* held: C buttons <-> D-pad */
       ACT_COUNT };
enum { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_START, PAD_L, PAD_R,
       PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_BUTTONS };
enum { PAD_LAYOUTS = 4, PAD_CUSTOM = 3 };

extern const char *pad_act_names[ACT_COUNT];
extern const char *pad_button_names[PAD_BUTTONS];
extern const char *pad_layout_names[PAD_LAYOUTS];
extern int pad_layout;
extern unsigned char pad_custom[PAD_BUTTONS];
const unsigned char *pad_map();

#endif
