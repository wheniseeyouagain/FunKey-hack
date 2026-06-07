/* This file is part of RetroFE.
 *
 * RetroFE is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * RetroFE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with RetroFE.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "Font.h"
#include "../SDL.h"
#include "../Utility/Log.h"
#include <SDL/SDL.h>
#include <SDL/SDL_ttf.h>
//#include <SDL/SDL_gfxBlitFunc.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

Font::Font(std::string fontPath, int fontSize, SDL_Color color)
    : texture(NULL)
    , fontPath_(fontPath)
    , fontSize_(fontSize)
    , color_(color)
    , font_(NULL)
    , fallbackFont_(NULL)
    , atlasWidth_(0)
    , atlasHeight_(0)
    , atlasX_(0)
    , atlasY_(0)
    , atlasRowHeight_(0)
    , initialized_(false)
{
}

Font::~Font()
{
    deInitialize();
}

SDL_Surface *Font::getTexture()
{
    return texture;
}

int Font::getHeight()
{
    return height;
}
int Font::getAscent()
{
    return ascent;
}
bool Font::getRect(unsigned int charCode, GlyphInfo &glyph)
{
    std::map<unsigned int, GlyphInfoBuild *>::iterator it = atlas.find(charCode);

    if(it != atlas.end())
    {
        GlyphInfoBuild *info = it->second;

        glyph = info->glyph;

        return true;
    }

    if (loadGlyph(charCode))
    {
        it = atlas.find(charCode);
        if (it != atlas.end())
        {
            glyph = it->second->glyph;
            return true;
        }
    }

    return false;
}

bool Font::initialize()
{
    if (initialized_)
        return true;

    font_ = TTF_OpenFont(fontPath_.c_str(), fontSize_);

    if (!font_)
    {
        std::stringstream ss;
        ss << "Could not open font '" << fontPath_ << "': " << TTF_GetError();
        Logger::write(Logger::ZONE_WARNING, "FontCache", ss.str());
    }

    if (fontPath_ != "/usr/share/fonts/droid/DroidSansFallbackFull.ttf" &&
        fontPath_ != "/usr/share/fonts/droid/DroidSansFallback.ttf")
    {
        fallbackFont_ = TTF_OpenFont("/usr/share/fonts/droid/DroidSansFallbackFull.ttf", fontSize_);
        if (!fallbackFont_)
        {
            fallbackFont_ = TTF_OpenFont("/usr/share/fonts/droid/DroidSansFallback.ttf", fontSize_);
        }
        if (!fallbackFont_)
        {
            std::stringstream ss;
            ss << "Could not open fallback font: " << TTF_GetError();
            Logger::write(Logger::ZONE_WARNING, "FontCache", ss.str());
        }
    }

    if (!font_)
    {
        if (fallbackFont_)
        {
            font_ = fallbackFont_;
        }
        else
        {
            std::stringstream ss;
            ss << "Could not open font: " << TTF_GetError();
            Logger::write(Logger::ZONE_ERROR, "FontCache", ss.str());
            return false;
        }
    }

    int x = 0;
    int y = 0;
    int atlasHeight = 0;
    int atlasWidth = 0;
    atlasWidth_ = 1024;
    atlasHeight_ = 1024;
    atlasX_ = 0;
    atlasY_ = 0;
    atlasRowHeight_ = 0;
    height = TTF_FontHeight(font_);
    ascent = TTF_FontAscent(font_);

    unsigned int rmask;
    unsigned int gmask;
    unsigned int bmask;
    unsigned int amask;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
    rmask = 0xff000000;
    gmask = 0x00ff0000;
    bmask = 0x0000ff00;
    amask = 0x000000ff;
#else
    rmask = 0x000000ff;
    gmask = 0x0000ff00;
    bmask = 0x00ff0000;
    amask = 0xff000000;
#endif

    texture = SDL_CreateRGBSurface(0, atlasWidth_, atlasHeight_, 32, rmask, gmask, bmask, amask);
    if (texture)
    {
        SDL_FillRect(texture, NULL, SDL_MapRGBA(texture->format, 0, 0, 0, 0));
    }

    for(unsigned short int i = 32; i < 128; ++i)
    {
        loadGlyph(i);
    }

    atlasWidth = atlasWidth_;
    atlasHeight = atlasHeight_;

    initialized_ = true;
    return true;
}

bool Font::growTexture(int minHeight)
{
    if (minHeight <= atlasHeight_)
        return true;

    int newHeight = atlasHeight_ ? atlasHeight_ : 1024;
    while (newHeight < minHeight)
        newHeight *= 2;

    unsigned int rmask;
    unsigned int gmask;
    unsigned int bmask;
    unsigned int amask;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
    rmask = 0xff000000;
    gmask = 0x00ff0000;
    bmask = 0x0000ff00;
    amask = 0x000000ff;
#else
    rmask = 0x000000ff;
    gmask = 0x0000ff00;
    bmask = 0x00ff0000;
    amask = 0xff000000;
#endif

    SDL_Surface *newTexture = SDL_CreateRGBSurface(0, atlasWidth_, newHeight, 32, rmask, gmask, bmask, amask);
    if (!newTexture)
        return false;
    SDL_FillRect(newTexture, NULL, SDL_MapRGBA(newTexture->format, 0, 0, 0, 0));
    SDL_BlitSurface(texture, NULL, newTexture, NULL);
    SDL_FreeSurface(texture);
    texture = newTexture;
    atlasHeight_ = newHeight;
    return true;
}

bool Font::loadGlyph(unsigned int charCode)
{
    if (atlas.find(charCode) != atlas.end())
        return true;

    TTF_Font *glyphFont = font_;
    SDL_Surface *surface = NULL;

    // For non-ASCII characters, try the fallback font first.
    // SDL_ttf 2.0.11 renders a box (tofu) for missing glyphs instead of
    // returning NULL, so we cannot rely on !surface to detect missing glyphs.
    if (charCode > 127 && fallbackFont_)
    {
        surface = TTF_RenderGlyph_Blended(fallbackFont_, charCode, color_);
        if (surface)
            glyphFont = fallbackFont_;
    }

    if (!surface)
    {
        surface = TTF_RenderGlyph_Blended(glyphFont, charCode, color_);
    }

    // If the first choice failed, try the other font
    if (!surface && fallbackFont_ && fallbackFont_ != glyphFont)
    {
        glyphFont = fallbackFont_;
        surface = TTF_RenderGlyph_Blended(glyphFont, charCode, color_);
    }
    if (!surface)
        return false;

    GlyphInfoBuild *info = new GlyphInfoBuild;
    memset(info, 0, sizeof(GlyphInfoBuild));

    if (TTF_GlyphMetrics(glyphFont, charCode,
            &info->glyph.minX, &info->glyph.maxX,
            &info->glyph.minY, &info->glyph.maxY,
            &info->glyph.advance) == -1)
    {
        SDL_FreeSurface(surface);
        delete info;
        return false;
    }

    if (atlasX_ + surface->w >= atlasWidth_)
    {
        atlasY_ += atlasRowHeight_;
        atlasX_ = 0;
        atlasRowHeight_ = 0;
    }
    if (atlasY_ + surface->h > atlasHeight_)
    {
        if (!growTexture(atlasY_ + surface->h))
        {
            SDL_FreeSurface(surface);
            delete info;
            return false;
        }
    }

    info->glyph.rect.w = surface->w;
    info->glyph.rect.h = surface->h;
    info->glyph.rect.x = atlasX_;
    info->glyph.rect.y = atlasY_;
    atlas[charCode] = info;

    SDL_SetAlpha(surface, 0, SDL_ALPHA_OPAQUE);
    SDL_BlitSurface(surface, NULL, texture, &info->glyph.rect);
    int surfaceHeight = surface->h;
    SDL_FreeSurface(surface);
    info->surface = NULL;

    atlasX_ += info->glyph.rect.w;
    if (surfaceHeight > atlasRowHeight_)
        atlasRowHeight_ = surfaceHeight;

    return true;
}

void Font::deInitialize()
{
    if(texture)
    {
        SDL_LockMutex(SDL::getMutex());
        //SDL_DestroyTexture(texture);
        SDL_FreeSurface(texture);
        texture = NULL;
        SDL_UnlockMutex(SDL::getMutex());
    }

    if (fallbackFont_ && fallbackFont_ != font_)
    {
        TTF_CloseFont(fallbackFont_);
        fallbackFont_ = NULL;
    }
    if (font_)
    {
        TTF_CloseFont(font_);
        font_ = NULL;
    }

    std::map<unsigned int, GlyphInfoBuild *>::iterator atlasIt = atlas.begin();
    while(atlasIt != atlas.end())
    {
        delete atlasIt->second;
        atlas.erase(atlasIt);
        atlasIt = atlas.begin();
    }

    initialized_ = false;
}


