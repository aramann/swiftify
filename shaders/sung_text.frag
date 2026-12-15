/*
 * Swiftify, a spotify player for desktop
 * Copyright (C) 2026  shred0s
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#version 440
// a lyric line sung up to where the song is: what is sung in one colour, the
// rest in another, with a soft edge sweeping across the word being sung.
// rows above the word's row are sung, rows below are not.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 sung;
    vec4 unsung;
    // how opaque the unsung part is
    float unsungAlpha;
    // the sweep's edge, in the item's pixels: its x, and the top and bottom
    // of the row the word being sung is on
    float edgeX;
    float rowTop;
    float rowBottom;
    // how wide the soft edge is, in pixels
    float feather;
    // the item's size, to turn texture coordinates into pixels
    vec2 size;
};

layout(binding = 1) uniform sampler2D source;

void main()
{
    vec2 at = qt_TexCoord0 * size;
    float done = at.y < rowTop ? 1.0
        : at.y < rowBottom ? clamp((edgeX - at.x) / max(feather, 0.5), 0.0, 1.0)
        : 0.0;
    vec3 colour = mix(unsung.rgb, sung.rgb, done);
    float alpha = mix(unsungAlpha, 1.0, done);
    // the text is drawn white, so its alpha is how much of the pixel it covers
    fragColor = vec4(colour * alpha, alpha) * (texture(source, qt_TexCoord0).a * qt_Opacity);
}
