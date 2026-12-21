/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <stdexcept>
#include <string>
#include <SDL3/SDL.h>
#include <SDL3/SDL_render.h>
#include <SDL3_image/SDL_image.h>

#include "gs2.hpp"
#include "paths.hpp"
#include "AssetAtlas.hpp"
#include "util/dialog.hpp"
#include "devices/displaypp/RGBA.hpp"

AssetAtlas_t::AssetAtlas_t(SDL_Renderer *renderer, const char *path, int target_w, int target_h) : renderer(renderer)
{
    elementCount = 1;
    elements = &default_element;

    const std::string filename = Paths::resource(path);
    SDL_Surface* original = IMG_Load(filename.c_str());
    if (!original) {
        system_failure(("Failed to load image: " + filename + "\n" + SDL_GetError()).c_str());
        return;
    }

    if (target_w > 0 && target_h > 0) {
        SDL_Surface* scaled = SDL_CreateSurface(target_w, target_h, PIXEL_FORMAT);
        if (scaled) {
            if (SDL_BlitSurfaceScaled(original, NULL, scaled, NULL, SDL_SCALEMODE_LINEAR))
                image = SDL_CreateTextureFromSurface(renderer, scaled);
            SDL_DestroySurface(scaled);
        }
        default_element = {0, 0, (float)target_w, (float)target_h};
    } else {
        image = SDL_CreateTextureFromSurface(renderer, original);
        default_element = {0, 0, (float)original->w, (float)original->h};
    }
    if (!image) system_failure(("Failed to create texture: " + filename + "\n" + SDL_GetError()).c_str());
    SDL_DestroySurface(original);
};

void AssetAtlas_t::set_elements(int NumElements, SDL_FRect *Elements)  {
    elementCount = NumElements;
    elements = Elements;
}

SDL_FRect AssetAtlas_t::get_rect(int id) {
    return elements[id];
}

void AssetAtlas_t::get_asset(int id, Asset_t &asset) {
    asset.image = image;
    asset.rect = elements[id];
}

void AssetAtlas_t::draw(int id, int dst_x, int dst_y) {
    if (id < 0 || id >= elementCount) {
        throw std::runtime_error("Invalid asset ID");
    }
    SDL_FRect srcrect = {(float)elements[id].x, (float)elements[id].y, (float)elements[id].w, (float)elements[id].h};
    SDL_FRect dstrect = {(float)dst_x, (float)dst_y, (float)elements[id].w, (float)elements[id].h};
    SDL_RenderTexture(renderer, image, &srcrect, &dstrect);
}

void AssetAtlas_t::draw(int id, int dst_x, int dst_y, int opacity) {
    if (id < 0 || id >= elementCount) {
        throw std::runtime_error("Invalid asset ID");
    }
    SDL_FRect srcrect = {(float)elements[id].x, (float)elements[id].y, (float)elements[id].w, (float)elements[id].h};
    SDL_FRect dstrect = {(float)dst_x, (float)dst_y, (float)elements[id].w, (float)elements[id].h};
    SDL_SetTextureAlphaMod(image, opacity);
    SDL_RenderTexture(renderer, image, &srcrect, &dstrect);
    SDL_SetTextureAlphaMod(image, 255);
}

AssetAtlas_t::~AssetAtlas_t() {
    SDL_DestroyTexture(image);
/*     if (elements) {
        delete[] elements;
    } */
}
