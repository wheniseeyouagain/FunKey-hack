/* menu_common.h - Shared function menu rendering for FunKey-OS
 * Used by: GMenu2X, RetroFE, Picoarch
 * Display style: vertical text list with highlight
 */
#pragma once

#include <SDL/SDL.h>
#include <SDL/SDL_ttf.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- Constants ---------- */
#define MC_SCREEN_W                 240
#define MC_SCREEN_H                 240
#define MC_FPS                      60
#define MC_ITEM_HEIGHT              40
#define MC_ITEM_START_Y             20

#define MC_FONT_TITLE_SIZE          16
#define MC_FONT_INFO_SIZE           14
#define MC_FONT_SMALL_SIZE          12

/* Colors */
#define MC_GRAY_R   85
#define MC_GRAY_G   85
#define MC_GRAY_B   85
#define MC_HI_R     255
#define MC_HI_G     204
#define MC_HI_B     0
#define MC_WHITE_R  236
#define MC_WHITE_G  236
#define MC_WHITE_B  236
#define MC_BG_R     40
#define MC_BG_G     40
#define MC_BG_B     48
#define MC_BG2_R    55
#define MC_BG2_G    55
#define MC_BG2_B    63

#define MC_PROGRESS_W 80
#define MC_PROGRESS_H 14

/* ---------- Types ---------- */
typedef enum {
    MC_VOLUME = 0,
    MC_BRIGHTNESS,
    MC_SAVE,
    MC_LOAD,
    MC_ASPECT_RATIO,
    MC_USB,
    MC_THEME,
    MC_LAUNCHER,
    MC_ADVANCED,
    MC_EXIT,
    MC_POWERDOWN,
    MC_NUM_TYPES
} MC_ItemType;

typedef struct MC_Context MC_Context;

/* ---------- Callbacks (must be provided by the host app) ---------- */
/* Return a text descriptor for the given item type, reflecting current state.
   For items with substate like volume/brightness, the host fills in via cbGetText.
   cbGetColor: return selected ? highlight_color : normal_color.
   These are only needed if the host wants custom formatting; otherwise
   menu_common uses built-in defaults. */

typedef void (*MC_GetTextFunc)(MC_Context *ctx, int itemIdx, int itemType,
                                char *buf, int bufSize);
typedef int  (*MC_GetItemCountFunc)(MC_Context *ctx);
typedef int  (*MC_GetItemTypeFunc)(MC_Context *ctx, int itemIdx);
typedef int  (*MC_OnActionFunc)(MC_Context *ctx, int itemIdx, int itemType,
                                int leftRight, int confirm);

/* ---------- Context ---------- */
struct MC_Context {
    /* SDL state */
    SDL_Surface *screen;        /* target surface (provided by host) */
    TTF_Font    *fontTitle;
    TTF_Font    *fontInfo;
    TTF_Font    *fontSmall;
    SDL_Color    colorNormal;
    SDL_Color    colorHighlight;

    /* Item management */
    int          selectedItem;  /* current selected index */
    int          numItems;
    int         *itemTypes;     /* array of MC_ItemType, length numItems */

    /* Progress bar values (updated by host before launch) */
    int          volumePct;
    int          brightnessPct;

    /* Callbacks */
    MC_GetItemCountFunc   cbGetCount;
    MC_GetItemTypeFunc    cbGetType;
    MC_GetTextFunc        cbGetText;
    MC_OnActionFunc       cbOnAction;

    /* Internal */
    SDL_Surface *backupScreen;
    int          backupKeyDelay;
    int          backupKeyInterval;
    int          stopLoop;
};

/* ---------- API ---------- */
/* Initialize a context. Host must set screen, fonts, callbacks, and
   itemTypes/numItems BEFORE calling MC_Run. */
void MC_Init(MC_Context *ctx);

/* Free resources allocated by MC_Init */
void MC_End(MC_Context *ctx);

/* Run the menu loop. Returns 0=resume, 1=exit game */
int  MC_Run(MC_Context *ctx);

/* Draw the progress bar helper (can be reused by host) */
void MC_DrawProgressBar(SDL_Surface *s, int x, int y, int w, int h,
                        int percentage);

#ifdef __cplusplus
}
#endif
