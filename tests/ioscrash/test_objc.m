/* tests/ioscrash: an Objective-C exception nobody catches, its reason with a link and a key the scrub must take out */
#import <Foundation/Foundation.h>
__attribute__((noinline, disable_tail_calls)) void throw_objc(void) { [NSException raise:@"SBTestException" format:@"bad link https://user:secret@example.com/a?key=0123456789abcdef0123 here"]; }
