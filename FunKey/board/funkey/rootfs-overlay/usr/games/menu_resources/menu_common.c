/* menu_common.c - Shared function menu rendering
 * Vertical text list style, used by GMenu2X / RetroFE / Picoarch.
 */

#include "menu_common.h"
#include <stdio.h>
#include <stdlib.h>

/* ---------- Progress bar drawer ---------- */
void MC_DrawProgressBar(SDL_Surface *s, int x, int y, int w, int h, int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int full  = pct / 10;
    int empty = 10 - full;
    for (int i = 0; i < full; i++) {
        SDL_Rect r = {x + i * (w / 10), y, w / 10, h};
        SDL_FillRect(s, &r, SDL_MapRGB(s->format, MC_GRAY_R, MC_GRAY_G, MC_GRAY_B));
    }
    for (int i = 0; i < empty; i++) {
        SDL_Rect r = {x + (full + i) * (w / 10), y, w / 10, h};
        SDL_FillRect(s, &r, SDL_MapRGB(s->format, MC_GRAY_R, MC_GRAY_G, MC_GRAY_B));
        SDL_Rect r2 = {r.x + 1, r.y + 1, r.w - 2, r.h - 2};
        SDL_FillRect(s, &r2, SDL_MapRGB(s->format, MC_WHITE_R, MC_WHITE_G, MC_WHITE_B));
    }
}

/* ---------- Draw a single menu row ---------- */
static void draw_item(MC_Context *ctx, int idx, int y, SDL_Surface *surf)
{
    int type = ctx->cbGetType ? ctx->cbGetType(ctx, idx) : (ctx->itemTypes ? ctx->itemTypes[idx] : idx);
    int selected = (idx == ctx->selectedItem);
    SDL_Color color = selected ? ctx->colorHighlight : ctx->colorNormal;

    /* Selection bar */
    if (selected) {
        SDL_Rect bar = {0, y - MC_ITEM_HEIGHT/2 + 2, MC_SCREEN_W, MC_ITEM_HEIGHT - 4};
        SDL_FillRect(surf, &bar, SDL_MapRGB(surf->format, MC_BG2_R, MC_BG2_G, MC_BG2_B));
    }

    /* Get text from host callback, or fallback */
    char buf[100] = "";
    if (ctx->cbGetText)
        ctx->cbGetText(ctx, idx, type, buf, sizeof(buf));
    else {
        /* Built-in default labels */
        const char *names[] = {
            "VOLUME", "BRIGHTNESS", "SAVE", "LOAD", "ASPECT RATIO",
            "USB", "THEME", "LAUNCHER", "ADVANCED", "EXIT GAME", "POWERDOWN"
        };
        int n = (int)(sizeof(names)/sizeof(names[0]));
        snprintf(buf, sizeof(buf), "%s", (type >= 0 && type < n) ? names[type] : "???");
    }

    SDL_Surface *txt = TTF_RenderText_Blended(ctx->fontTitle, buf, color);
    if (txt) {
        SDL_Rect pos = {12, y - txt->h/2};
        SDL_BlitSurface(txt, NULL, surf, &pos);
        SDL_FreeSurface(txt);
    }

    /* Progress bars for volume/brightness */
    if (type == MC_VOLUME) {
        MC_DrawProgressBar(surf, MC_SCREEN_W - MC_PROGRESS_W - 12,
                           y - MC_PROGRESS_H/2, MC_PROGRESS_W, MC_PROGRESS_H,
                           ctx->volumePct);
    } else if (type == MC_BRIGHTNESS) {
        MC_DrawProgressBar(surf, MC_SCREEN_W - MC_PROGRESS_W - 12,
                           y - MC_PROGRESS_H/2, MC_PROGRESS_W, MC_PROGRESS_H,
                           ctx->brightnessPct);
    }
}

/* ---------- Full screen refresh ---------- */
static void refresh_screen(MC_Context *ctx)
{
    SDL_Surface *surf = ctx->screen;
    SDL_FillRect(surf, NULL, SDL_MapRGB(surf->format, MC_BG_R, MC_BG_G, MC_BG_B));

    int totalH = ctx->numItems * MC_ITEM_HEIGHT;
    int startY = (MC_SCREEN_H - totalH) / 2;
    if (startY < MC_ITEM_START_Y) startY = MC_ITEM_START_Y;

    for (int i = 0; i < ctx->numItems; i++) {
        int y = startY + i * MC_ITEM_HEIGHT + MC_ITEM_HEIGHT/2;
        draw_item(ctx, i, y, surf);
    }

    /* Title bar */
    SDL_Rect tb = {0, 0, MC_SCREEN_W, 18};
    SDL_FillRect(surf, &tb, SDL_MapRGB(surf->format, MC_BG2_R, MC_BG2_G, MC_BG2_B));
    SDL_Surface *ts = TTF_RenderText_Blended(ctx->fontSmall, "FUNKEY MENU", ctx->colorNormal);
    if (ts) {
        SDL_Rect tp = {(MC_SCREEN_W - ts->w)/2, (18 - ts->h)/2};
        SDL_BlitSurface(ts, NULL, surf, &tp);
        SDL_FreeSurface(ts);
    }
    SDL_Rect sep = {0, 18, MC_SCREEN_W, 1};
    SDL_FillRect(surf, &sep, SDL_MapRGB(surf->format, MC_GRAY_R, MC_GRAY_G, MC_GRAY_B));

    SDL_Flip(surf);
}

/* ---------- Init / End ---------- */
void MC_Init(MC_Context *ctx)
{
    ctx->colorNormal    = (SDL_Color){MC_GRAY_R, MC_GRAY_G, MC_GRAY_B};
    ctx->colorHighlight = (SDL_Color){MC_HI_R,   MC_HI_G,   MC_HI_B};
    ctx->stopLoop       = 0;
    ctx->selectedItem   = 0;
    ctx->volumePct      = 0;
    ctx->brightnessPct  = 0;
    ctx->numItems       = ctx->cbGetCount ? ctx->cbGetCount(ctx) : 0;

    /* Backup current screen */
    ctx->backupScreen = SDL_CreateRGBSurface(SDL_SWSURFACE, ctx->screen->w, ctx->screen->h,
                                              32, 0, 0, 0, 0);
    SDL_BlitSurface(ctx->screen, NULL, ctx->backupScreen, NULL);
}

void MC_End(MC_Context *ctx)
{
    if (ctx->backupScreen) {
        SDL_FreeSurface(ctx->backupScreen);
        ctx->backupScreen = NULL;
    }
    if (ctx->itemTypes) {
        free(ctx->itemTypes);
        ctx->itemTypes = NULL;
    }
}

/* ---------- Main loop ---------- */
int MC_Run(MC_Context *ctx)
{
    SDL_Event ev;
    uint32_t prevMs = SDL_GetTicks();
    int needRefresh  = 1;
    int returnCode   = 0;

    /* Save & set key repeat */
    SDL_GetKeyRepeat(&ctx->backupKeyDelay, &ctx->backupKeyInterval);
    SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL);

    while (!ctx->stopLoop) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                ctx->stopLoop = 1;
                returnCode = 1;
                break;
            }
            if (ev.type != SDL_KEYDOWN) continue;

            int sym = ev.key.keysym.sym;
            int curIdx  = ctx->selectedItem;
            int curType = ctx->cbGetType ? ctx->cbGetType(ctx, curIdx) : curIdx;

            switch (sym) {
            case SDLK_q:
            case SDLK_ESCAPE:
                ctx->stopLoop = 1;
                break;

            case SDLK_d:
            case SDLK_DOWN:
                ctx->selectedItem++;
                if (ctx->selectedItem >= ctx->numItems) ctx->selectedItem = 0;
                needRefresh = 1;
                break;

            case SDLK_u:
            case SDLK_UP:
                ctx->selectedItem--;
                if (ctx->selectedItem < 0) ctx->selectedItem = ctx->numItems - 1;
                needRefresh = 1;
                break;

            case SDLK_l:
            case SDLK_LEFT:
                if (ctx->cbOnAction)
                    ctx->cbOnAction(ctx, curIdx, curType, -1, 0);
                needRefresh = 1;
                break;

            case SDLK_r:
            case SDLK_RIGHT:
                if (ctx->cbOnAction)
                    ctx->cbOnAction(ctx, curIdx, curType, 1, 0);
                needRefresh = 1;
                break;

            case SDLK_a:
            case SDLK_RETURN:
                if (ctx->cbOnAction)
                    ctx->cbOnAction(ctx, curIdx, curType, 0, 1);
                needRefresh = 1;
                break;

            default:
                break;
            }
        }

        if (needRefresh) {
            refresh_screen(ctx);
            needRefresh = 0;
        }

        uint32_t now = SDL_GetTicks();
        if (now - prevMs < 1000/MC_FPS)
            SDL_Delay(1000/MC_FPS - (now - prevMs));
        prevMs = SDL_GetTicks();
    }

    /* Restore key repeat */
    SDL_EnableKeyRepeat(ctx->backupKeyDelay, ctx->backupKeyInterval);

    /* Restore screen */
    SDL_BlitSurface(ctx->backupScreen, NULL, ctx->screen, NULL);
    SDL_Flip(ctx->screen);

    return returnCode;
}
