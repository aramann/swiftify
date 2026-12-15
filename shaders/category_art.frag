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
// a category card's cover, as spotify shows it: tilted, with a soft shadow,
// leaning out past the card's corner and cut off by the card's own rounded
// edge. drawn over the whole card in one pass: the turn and both cuts are
// worked out here, so nothing is drawn to a layer first.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // the card's size and rounding, in pixels
    vec2 itemSize;
    float radius;
    // the cover's centre and side on the card, its rounding, in pixels
    vec2 artCenter;
    float artSide;
    float artRadius;
    // radians, clockwise
    float angle;
    // how dark its shadow is, 0 for none
    float shadowStrength;
};

layout(binding = 1) uniform sampler2D source;

// how far a point is outside a rounded box of half size `half` centred on
// the origin; negative inside
float roundedBox(vec2 point, vec2 halfSize, float rounding)
{
    vec2 corner = abs(point) - halfSize + rounding;
    return length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - rounding;
}

// a point on the card, in the cover's own unturned frame
vec2 coverFrame(vec2 point)
{
    float cosine = cos(angle);
    float sine = sin(angle);
    vec2 offset = point - artCenter;
    return vec2(cosine * offset.x + sine * offset.y, -sine * offset.x + cosine * offset.y);
}

void main()
{
    vec2 point = qt_TexCoord0 * itemSize;
    float card = clamp(0.5 - roundedBox(point - itemSize * 0.5, itemSize * 0.5, radius), 0.0, 1.0);
    if (card <= 0.0) {
        fragColor = vec4(0.0);
        return;
    }

    vec2 halfSide = vec2(artSide * 0.5);
    vec2 inCover = coverFrame(point);
    float cover = clamp(0.5 - roundedBox(inCover, halfSide, artRadius), 0.0, 1.0);
    // the shadow falls a little down the card, its edge spread soft
    float shadowDistance = roundedBox(coverFrame(point - vec2(0.0, artSide * 0.04)), halfSide, artRadius);
    float shadow = shadowStrength * (1.0 - smoothstep(-artSide * 0.04, artSide * 0.12, shadowDistance));

    vec4 art = texture(source, clamp(inCover / artSide + 0.5, 0.0, 1.0)) * cover;
    vec4 under = vec4(0.0, 0.0, 0.0, shadow) * (1.0 - art.a);
    fragColor = (art + under) * card * qt_Opacity;
}
