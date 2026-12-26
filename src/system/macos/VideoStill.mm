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

#include "system/macos/VideoStill.h"

#import <AVFoundation/AVFoundation.h>

namespace swiftify {

QImage videoStill(const QString &path, qint64 ms, int maxSize)
{
    @autoreleasepool {
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:path.toNSString()] options:nil];
        AVAssetImageGenerator *generator = [AVAssetImageGenerator assetImageGeneratorWithAsset:asset];
        generator.appliesPreferredTrackTransform = YES;
        generator.maximumSize = CGSizeMake(maxSize, maxSize);

        // shared with the handler, which may still come after the wait gave up
        __block CGImageRef made = nullptr;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [generator generateCGImageAsynchronouslyForTime:CMTimeMake(ms, 1000)
                                      completionHandler:^(CGImageRef image, CMTime, NSError *) {
            made = image ? CGImageRetain(image) : nullptr;
            dispatch_semaphore_signal(done);
        }];
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0) {
            [generator cancelAllCGImageGeneration];
            // a cancelled one is told so
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        }
        if (!made) {
            return {};
        }
        QImage still(int(CGImageGetWidth(made)), int(CGImageGetHeight(made)), QImage::Format_RGBA8888_Premultiplied);
        still.fill(Qt::transparent);
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef context = CGBitmapContextCreate(still.bits(), size_t(still.width()), size_t(still.height()), 8,
                                                     size_t(still.bytesPerLine()), space,
                                                     uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big));
        if (context) {
            CGContextDrawImage(context, CGRectMake(0, 0, still.width(), still.height()), made);
            CGContextRelease(context);
        }
        CGColorSpaceRelease(space);
        CGImageRelease(made);
        return context ? still : QImage();
    }
}

} // namespace swiftify
