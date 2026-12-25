#include "wiAppleHelper.h"
#include "wiGraphics.h"
#include "wiHelper.h"
#include "wiInput.h"

#import <Foundation/Foundation.h>
__asm__(".linker_option \"-framework\", \"Foundation\"");

namespace wi::apple
{

std::string GetApplicationSupportPath()
{
	NSFileManager* fileManager = [NSFileManager defaultManager];
		
		NSURL* supportURL = [[fileManager URLsForDirectory:NSApplicationSupportDirectory
												  inDomains:NSUserDomainMask] firstObject];
		
		if (supportURL) {
			// Create the directory if it doesn't exist
			if (![fileManager fileExistsAtPath:supportURL.path]) {
				[fileManager createDirectoryAtURL:supportURL
					  withIntermediateDirectories:YES
									   attributes:nil
											error:nil];
			}
			
			return std::string([supportURL.path UTF8String]);
		}
		
		return "";
}

}

#ifdef PLATFORM_MACOS
__asm__(".linker_option \"-framework\", \"AppKit\"");
__asm__(".linker_option \"-framework\", \"CoreGraphics\"");
#include <AppKit/AppKit.h>
#include <CoreGraphics/CoreGraphics.h>

#include <mach-o/dyld.h>

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

namespace wi::apple
{

void SetMetalLayerToWindow(void* _window, void* _layer)
{
	NSWindow* window = (__bridge NSWindow*)_window;
	if (!window)
		return;
	CAMetalLayer* layer = (__bridge CAMetalLayer*)_layer;
	if (!layer)
		return;
	window.contentView.wantsLayer = true;
	window.contentView.layer = layer;
}

void* GetViewFromWindow(void* handle)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	if (!window)
		return nullptr;

	NSView* contentView = window.contentView;
	return (__bridge void*)contentView;
}

XMUINT2 GetWindowSizeNoScaling(void* handle)
{
	if (!handle)
		return XMUINT2(0, 0);

	NSWindow* window = (__bridge NSWindow*)handle;
	NSView* contentView = window.contentView;
	if (!contentView)
		return XMUINT2(0, 0);

	CGRect bounds = contentView.bounds;

	uint32_t pixelWidth  = (uint32_t)round(bounds.size.width);
	uint32_t pixelHeight = (uint32_t)round(bounds.size.height);

	return XMUINT2(pixelWidth, pixelHeight);
}
XMUINT2 GetWindowSize(void* handle)
{
	if (!handle)
		return XMUINT2(0, 0);

	NSWindow* window = (__bridge NSWindow*)handle;
	NSView* contentView = window.contentView;
	if (!contentView)
		return XMUINT2(0, 0);

	CGRect bounds = contentView.bounds;
	CGFloat scale = window.backingScaleFactor;  // 1.0 on non-Retina, 2.0 on Retina

	uint32_t pixelWidth  = (uint32_t)round(bounds.size.width * scale);
	uint32_t pixelHeight = (uint32_t)round(bounds.size.height * scale);

	return XMUINT2(pixelWidth, pixelHeight);
}

float GetDPIForWindow(void* handle)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	if (!window || !window.screen)
		return 96.0f;
	CGFloat scale = window.screen.backingScaleFactor;
	return scale * 96.0f;
}

XMFLOAT2 GetMousePositionInWindow(void* handle)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	NSView* view = (__bridge NSView*)GetViewFromWindow(handle);
	if (!window || !view)
		return XMFLOAT2(-1.f, -1.f);
	NSPoint mouseLocScreen = [NSEvent mouseLocation];
	NSPoint mouseInWindow = [window convertRectFromScreen:NSMakeRect(mouseLocScreen.x, mouseLocScreen.y, 0, 0)].origin;
	NSPoint mouseInView = [view convertPoint:mouseInWindow fromView:nil];
	CGFloat heightPoints = view.bounds.size.height;
	mouseInView.y = heightPoints - mouseInView.y;
	CGFloat scale = view.window.backingScaleFactor;
	return XMFLOAT2((float)(mouseInView.x * scale), (float)(mouseInView.y * scale));
}
void SetMousePositionInWindow(void* handle, XMFLOAT2 value)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	if (!window)
		return;
	NSView* view = window.contentView;
	if (!view)
		return;
	CGFloat scale = view.window.backingScaleFactor;
	CGFloat pixelX = value.x;
	CGFloat pixelY = value.y;
	CGFloat pointX = pixelX / scale;
	CGFloat pointY = pixelY / scale;
	CGFloat heightPoints = view.bounds.size.height;
	CGFloat flippedY = heightPoints - pointY;
	NSPoint localPointInView = NSMakePoint(pointX, flippedY);
	NSPoint pointInWindow = [view convertPoint:localPointInView toView:nil];
	NSPoint pointOnScreen = [window convertPointToScreen:pointInWindow];
	NSScreen* screen = window.screen;
	CGFloat screenHeight = screen.frame.size.height;
	pointOnScreen.y = screenHeight - pointOnScreen.y;
	CGWarpMouseCursorPosition(pointOnScreen);
}

int MessageBox(const char* title, const char* message, const char* buttons)
{
	@autoreleasepool {
		NSAlert *alert = [[NSAlert alloc] init];
		[alert setMessageText:@(title)];
		[alert setInformativeText:@(message)];
		[alert setAlertStyle:NSAlertStyleInformational];
		
		if (buttons == nullptr)
		{
			[alert addButtonWithTitle:@"OK"];
			[alert runModal];
		}
		else if (strcmp(buttons, "YesNo") == 0)
		{
			[alert addButtonWithTitle:@"Yes"];
			[alert addButtonWithTitle:@"No"];
			NSInteger button = [alert runModal];
			switch (button) {
				case NSAlertFirstButtonReturn:  return (int)wi::helper::MessageBoxResult::Yes;
				case NSAlertSecondButtonReturn: return (int)wi::helper::MessageBoxResult::No;
				default:  return (int)wi::helper::MessageBoxResult::Cancel;
			}
		}
		else if (strcmp(buttons, "YesNoCancel") == 0)
		{
			[alert addButtonWithTitle:@"Yes"];
			[alert addButtonWithTitle:@"No"];
			[alert addButtonWithTitle:@"Cancel"];
			NSInteger button = [alert runModal];
			switch (button) {
				case NSAlertFirstButtonReturn:  return (int)wi::helper::MessageBoxResult::Yes;
				case NSAlertSecondButtonReturn: return (int)wi::helper::MessageBoxResult::No;
				default:  return (int)wi::helper::MessageBoxResult::Cancel;
			}
		}
		else if (strcmp(buttons, "OKCancel") == 0)
		{
			[alert addButtonWithTitle:@"OK"];
			[alert addButtonWithTitle:@"Cancel"];
			NSInteger button = [alert runModal];
			switch (button) {
				case NSAlertFirstButtonReturn:  return (int)wi::helper::MessageBoxResult::OK;
				default:  return (int)wi::helper::MessageBoxResult::Cancel;
			}
		}
		else if (strcmp(buttons, "AbortRetryIgnore") == 0)
		{
			[alert addButtonWithTitle:@"Abort"];
			[alert addButtonWithTitle:@"Retry"];
			[alert addButtonWithTitle:@"Ignore"];
			NSInteger button = [alert runModal];
			switch (button) {
				case NSAlertFirstButtonReturn:  return (int)wi::helper::MessageBoxResult::Abort;
				case NSAlertSecondButtonReturn:  return (int)wi::helper::MessageBoxResult::Retry;
				default:  return (int)wi::helper::MessageBoxResult::Ignore;
			}
		}

	}
	return (int)wi::helper::MessageBoxResult::OK;
}

std::string GetResourcePath()
{
	NSBundle* bundle = [NSBundle mainBundle];
	if (bundle.bundlePath.length > 0 &&
		[bundle.bundlePath.pathExtension isEqualToString:@"app"])
	{
		// running inside .app bundle
		NSString* resourcePath = [[NSBundle mainBundle] resourcePath];
		return std::string([resourcePath UTF8String]);
	}
	// console app:
	return std::filesystem::current_path();
}

std::string GetExecutablePath()
{
	char rawPath[PATH_MAX];
	uint32_t rawLength = sizeof(rawPath);
	
	if (_NSGetExecutablePath(rawPath, &rawLength) != 0)
		return {};
	
	char* resolved = realpath(rawPath, nullptr);
	if (!resolved)
		return {};
	
	std::string path(resolved);
	free(resolved);
	return path;
}

void CursorInit(void** cursor_table)
{
	cursor_table[wi::input::CURSOR_DEFAULT] = (__bridge void*)[NSCursor arrowCursor];
	cursor_table[wi::input::CURSOR_TEXTINPUT] = (__bridge void*)[NSCursor IBeamCursor];
	cursor_table[wi::input::CURSOR_RESIZEALL] = (__bridge void*)[NSCursor closedHandCursor];
	cursor_table[wi::input::CURSOR_RESIZE_NS] = (__bridge void*)[NSCursor resizeUpDownCursor];
	cursor_table[wi::input::CURSOR_RESIZE_EW] = (__bridge void*)[NSCursor resizeLeftRightCursor];
	cursor_table[wi::input::CURSOR_RESIZE_NESW] = (__bridge void*)[NSCursor closedHandCursor];
	cursor_table[wi::input::CURSOR_RESIZE_NWSE] = (__bridge void*)[NSCursor closedHandCursor];
	cursor_table[wi::input::CURSOR_HAND] = (__bridge void*)[NSCursor pointingHandCursor];
	cursor_table[wi::input::CURSOR_NOTALLOWED] = (__bridge void*)[NSCursor operationNotAllowedCursor];
}
void CursorSet(void* cursor)
{
	NSCursor* _cursor = (__bridge NSCursor*)cursor;
	[_cursor set];
}
void CursorHide(bool hide)
{
	static bool hidden = false;
	if (hide)
	{
		if (!hidden)
		{
			hidden = true;
			[NSCursor hide];
		}
	}
	else
	{
		hidden = false;
		[NSCursor unhide];
	}
}

void SetWindowTitle(void* handle, const char* title)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	window.title = [NSString stringWithUTF8String:title];
}

void SetWindowFullScreen(void* handle, bool fullscreen)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	if (window == nil)
		return;
	bool isCurrentlyFullscreen = (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
	if (isCurrentlyFullscreen == fullscreen)
		return;
	if (fullscreen)
	{
		NSWindowCollectionBehavior currentBehavior = window.collectionBehavior;
		if ((currentBehavior & NSWindowCollectionBehaviorFullScreenPrimary) == 0 &&
			(currentBehavior & NSWindowCollectionBehaviorFullScreenAuxiliary) == 0) {
			window.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
		}
	}
	[window toggleFullScreen:nil];
}

bool IsWindowFullScreen(void* handle)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	if (window == nil)
		return false;
	return (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

void OpenUrl(const char* url)
{
	@autoreleasepool
	{
		NSString* nsurl = [NSString stringWithUTF8String:url];
		NSURL* nsURL = [NSURL URLWithString:nsurl];
		
		if (nsURL)
		{
			[[NSWorkspace sharedWorkspace] openURL:nsURL];
		}
	}
}

std::string GetClipboardText()
{
	std::string ret;
	NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
	NSString* available = [pasteboard availableTypeFromArray: [NSArray arrayWithObject:NSPasteboardTypeString]];
	if (![available isEqualToString:NSPasteboardTypeString])
		return ret;
	NSString* string = [pasteboard stringForType:NSPasteboardTypeString];
	if (string == nil)
		return ret;
	const char* string_c = (const char*)[string UTF8String];
	size_t string_len = strlen(string_c);
	ret.resize((int)string_len);
	strcpy(ret.data(), string_c);
	return ret;
}
void SetClipboardText(const char* str)
{
	NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
	[pasteboard declareTypes:[NSArray arrayWithObject:NSPasteboardTypeString] owner:nil];
	[pasteboard setString:[NSString stringWithUTF8String:str] forType:NSPasteboardTypeString];
}

void SetClipboardImagePNG(const void* data, size_t size)
{
	if (data == nullptr || size == 0)
		return;

	auto apply = ^{
		@autoreleasepool
		{
			NSData* png = [NSData dataWithBytes:data length:size];
			if (png == nil)
				return;

			NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
			[pasteboard clearContents];
			[pasteboard declareTypes:@[NSPasteboardTypePNG] owner:nil];
			[pasteboard setData:png forType:NSPasteboardTypePNG];
		}
	};

	if ([NSThread isMainThread])
		apply();
	else
		dispatch_sync(dispatch_get_main_queue(), apply);
}

void* CreateCursorFromARGB8ImageData(const void* data, uint32_t width, uint32_t height, int hotspotX, int hotspotY)
{
	const size_t bytesPerRow = width * sizeof(uint32_t);
	NSBitmapImageRep* bitmap = [[NSBitmapImageRep alloc]
								initWithBitmapDataPlanes: nullptr
								pixelsWide: width
								pixelsHigh: height
								bitsPerSample: 8
								samplesPerPixel: 4
								hasAlpha: YES
								isPlanar: NO
								colorSpaceName: NSDeviceRGBColorSpace
								bitmapFormat: NSBitmapFormatAlphaNonpremultiplied | NSBitmapFormatAlphaFirst
								bytesPerRow: bytesPerRow
								bitsPerPixel: 32];
	
	uint8_t* dst = [bitmap bitmapData];
	size_t bytesToCopy = size_t(height) * bytesPerRow;
	std::memcpy(dst, data, bytesToCopy);
	
	NSImage* image = [[NSImage alloc] initWithSize:NSMakeSize(width, height)];
	[image addRepresentation:bitmap];
	
	NSCursor* cursor = [[NSCursor alloc]
						initWithImage:image
						hotSpot:NSMakePoint(hotspotX, hotspotY)];
	
	static wi::vector<NSCursor*> cursors; // Lifetime extender, a proper solution would require engine to know about autorelease pools lifetimes and manage cursor lifetime with that
	cursors.push_back(cursor);
	
	return (__bridge void*)cursor;
}
void GetSafeArea(void* _window, float& left, float& right, float& top, float& bottom)
{
	
}

bool IsWindowHDRCapable(void* handle)
{
	NSWindow* window = (__bridge NSWindow*)handle;
	NSScreen* screen = (window && window.screen) ? window.screen : [NSScreen mainScreen];
	if (!screen)
		return false;
	if (@available(macOS 10.15, *))
	{
		// This is the headroom the display can reach, independent of the current brightness setting
		return screen.maximumPotentialExtendedDynamicRangeColorComponentValue > 1.0;
	}
	return false;
}

}

#elif defined(PLATFORM_IOS)

__asm__(".linker_option \"-framework\", \"UIKit\"");
#include <UIKit/UIKit.h>
#include <QuartzCore/QuartzCore.h>

namespace wi::apple
{

void SetMetalLayerToWindow(void* _window, void* _layer)
{
	UIWindow* window = (__bridge UIWindow*)_window;
	if (!window || !window.rootViewController)
		return;
	
	CAMetalLayer* metalLayer = (__bridge CAMetalLayer*)_layer;
	if (!metalLayer)
		return;
	
	UIView* mainView = window.rootViewController.view;
	
	CAMetalLayer* viewLayer = (CAMetalLayer*)mainView.layer;
	
	if (metalLayer != viewLayer) {
		metalLayer.frame = viewLayer.frame;
		metalLayer.contentsScale = viewLayer.contentsScale;
		[mainView.layer addSublayer:metalLayer];
	}
}

void* GetViewFromWindow(void* handle)
{
	UIWindow* window = (__bridge UIWindow*)handle;
	if (!window || !window.rootViewController)
		return nullptr;
	
	UIView* view = window.rootViewController.view;
	return (__bridge void*)view;
}

XMUINT2 GetWindowSizeNoScaling(void* handle)
{
	if (!handle)
		return XMUINT2(0, 0);
	
	UIWindow* window = (__bridge UIWindow*)handle;
	UIView* view = window.rootViewController ? window.rootViewController.view : nil;
	if (!view)
		return XMUINT2(0, 0);
	
	CGRect bounds = view.bounds;
	uint32_t pixelWidth  = (uint32_t)round(bounds.size.width);
	uint32_t pixelHeight = (uint32_t)round(bounds.size.height);
	
	return XMUINT2(pixelWidth, pixelHeight);
}

XMUINT2 GetWindowSize(void* handle)
{
	if (!handle)
		return XMUINT2(0, 0);
	
	UIWindow* window = (__bridge UIWindow*)handle;
	UIView* view = window.rootViewController ? window.rootViewController.view : nil;
	if (!view)
		return XMUINT2(0, 0);
	
	CGRect bounds = view.bounds;
	CGFloat scale = window.screen.scale;
	
	uint32_t pixelWidth  = (uint32_t)round(bounds.size.width * scale);
	uint32_t pixelHeight = (uint32_t)round(bounds.size.height * scale);
	
	return XMUINT2(pixelWidth, pixelHeight);
}

float GetDPIForWindow(void* handle)
{
	UIWindow* window = (__bridge UIWindow*)handle;
	if (!window || !window.screen)
		return 96.0f;
	
	CGFloat scale = window.screen.scale;
	return scale * 96.0f;
}

XMFLOAT2 GetMousePositionInWindow(void* handle)
{
	return XMFLOAT2(-1.f, -1.f); // TODO primary touch should act as mouse
}

void SetMousePositionInWindow(void* handle, XMFLOAT2 value)
{
}

int MessageBox(const char* title, const char* message, const char* buttons)
{
	return (int)wi::helper::MessageBoxResult::OK;
}

std::string GetResourcePath()
{
	NSString* resourcePath = [[NSBundle mainBundle] resourcePath];
	return std::string([resourcePath UTF8String]);
}

std::string GetExecutablePath()
{
	NSString* bundlePath = [[NSBundle mainBundle] bundlePath];
	return std::string([bundlePath UTF8String]);
}

void CursorInit(void** cursor_table)
{
	for (int i = 0; i < wi::input::CURSOR_COUNT; ++i)
		cursor_table[i] = nullptr;
}

void CursorSet(void* cursor)
{
}

void CursorHide(bool hide)
{
}

void SetWindowFullScreen(void* handle, bool fullscreen)
{
}

bool IsWindowFullScreen(void* handle)
{
	return true;
}

void OpenUrl(const char* url)
{
	@autoreleasepool
	{
		NSString* nsurl = [NSString stringWithUTF8String:url];
		NSURL* nsURL = [NSURL URLWithString:nsurl];
		
		if (nsURL)
		{
			[UIApplication.sharedApplication openURL:nsURL options:@{} completionHandler:nil];
		}
	}
}

std::string GetClipboardText()
{
	std::string ret;
	UIPasteboard* pasteboard = [UIPasteboard generalPasteboard];
	NSString* string = pasteboard.string;
	
	if (string)
	{
		const char* cstr = [string UTF8String];
		ret = cstr;
	}
	return ret;
}

void SetClipboardText(const char* str)
{
	UIPasteboard* pasteboard = [UIPasteboard generalPasteboard];
	pasteboard.string = [NSString stringWithUTF8String:str];
}

void SetClipboardImagePNG(const void* data, size_t size)
{
	if (data == nullptr || size == 0)
		return;

	auto apply = ^{
		@autoreleasepool
		{
			NSData* png = [NSData dataWithBytes:data length:size];
			UIImage* image = [UIImage imageWithData:png];
			if (image == nil)
				return;

			[UIPasteboard generalPasteboard].image = image;
		}
	};

	if ([NSThread isMainThread])
		apply();
	else
		dispatch_sync(dispatch_get_main_queue(), apply);
}

void* CreateCursorFromARGB8ImageData(const void* data, uint32_t width, uint32_t height, int hotspotX, int hotspotY)
{
	return nullptr;
}
void GetSafeArea(void* _window, float& left, float& right, float& top, float& bottom)
{
	UIWindow* window = (__bridge UIWindow*)_window;
	if (!window || !window.rootViewController)
		return;
	
	UIView* mainView = window.rootViewController.view;
	UIEdgeInsets insets = mainView.safeAreaInsets;

	CGFloat leftInset   = insets.left;
	CGFloat rightInset  = insets.right;
	CGFloat topInset    = insets.top;
	CGFloat bottomInset = insets.bottom;
	
	left = leftInset;
	right = rightInset;
	top = topInset;
	bottom = bottomInset;
}

bool IsWindowHDRCapable(void* _window)
{
	UIWindow* window = (__bridge UIWindow*)_window;
	UIScreen* screen = (window && window.screen) ? window.screen : [UIScreen mainScreen];
	if (!screen)
		return false;
	if (@available(iOS 16.0, *))
	{
		return screen.potentialEDRHeadroom > 1.0;
	}
	return false;
}

} // namespace wi::apple
#endif

#if defined(PLATFORM_MACOS) || defined(PLATFORM_IOS)
#import <QuartzCore/QuartzCore.h>
#import <CoreGraphics/CoreGraphics.h>

namespace wi::apple
{

bool SetMetalLayerColorSpace(void* _layer, wi::graphics::ColorSpace colorspace)
{
	CAMetalLayer* layer = (__bridge CAMetalLayer*)_layer;
	if (!layer)
		return false;

	if (@available(macOS 11.0, iOS 16.0, *))
	{
		CFStringRef name = nullptr;
		switch (colorspace)
		{
		case wi::graphics::ColorSpace::HDR10_ST2084:
			name = kCGColorSpaceITUR_2100_PQ;
			break;
		case wi::graphics::ColorSpace::HDR_LINEAR:
			name = kCGColorSpaceExtendedLinearSRGB;
			break;
		default:
			break;
		}
		if (name != nullptr)
		{
			CGColorSpaceRef cs = CGColorSpaceCreateWithName(name);
			if (cs != nullptr)
			{
				layer.wantsExtendedDynamicRangeContent = YES;
				layer.colorspace = cs; // retained by the layer
				CGColorSpaceRelease(cs);
				return true;
			}
		}

		// SDR, or the HDR color space could not be created: reset to default (non-EDR) state
		layer.wantsExtendedDynamicRangeContent = NO;
		layer.colorspace = nil;
	}
	// Before these OS versions the layer is never modified, so it stays in default SDR state
	return colorspace == wi::graphics::ColorSpace::SRGB;
}

} // namespace wi::apple
#endif
