/* G5 Sensors: every temperature, fan, power, current and voltage of a Power Mac
 * G5 in the menu bar. For Mac OS X 10.4; see README.md.
 *
 *     G5 Sensors                      the menu bar
 *     G5 Sensors --print              all values once, as text
 *     G5 Sensors --log SECONDS        a line of values every so often, until Ctrl-C */
#import <Cocoa/Cocoa.h>

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "sensors.h"

#ifndef EVERY
#define EVERY 2.0                  /* seconds between two readings */
#endif

static NSString *const titles[KINDS] = {
    @"Temperatures", @"Fans", @"Power", @"Currents", @"Voltages"
};

@interface SensorMenu : NSObject
{
    sensors all;
    NSStatusItem *item;
    NSMenu *menu;
    NSMutableArray *rows;       /* menu items, in the order of all.list */
    NSMutableArray *shown;      /* keys of the values in the menu bar */
    NSDictionary *plain, *strong, *alarm, *bar, *barAlarm;
}
- (void)update:(NSTimer *)timer;
- (void)toggle:(id)sender;
- (void)restart:(id)sender;
@end

@implementation SensorMenu

- (NSDictionary *)styleWithFont:(NSFont *)font color:(NSColor *)color columns:(BOOL)columns
{
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithObject:font forKey:NSFontAttributeName];
    if (columns) {
        /* The name, then four columns that end at the same place. */
        static const float ends[] = { 240, 320, 400, 480 };
        NSMutableParagraphStyle *p = [[[NSParagraphStyle defaultParagraphStyle] mutableCopy] autorelease];
        NSMutableArray *stops = [NSMutableArray array];
        unsigned i;
        for (i = 0; i < sizeof ends / sizeof *ends; i++)
            [stops addObject:[[[NSTextTab alloc] initWithType:NSRightTabStopType
                                                     location:ends[i]] autorelease]];
        [p setTabStops:stops];
        [d setObject:p forKey:NSParagraphStyleAttributeName];
    }
    if (color)
        [d setObject:color forKey:NSForegroundColorAttributeName];
    return [d retain];
}

- (NSMenuItem *)addTitle:(NSString *)title action:(SEL)action
{
    NSMenuItem *m = [menu addItemWithTitle:title action:action keyEquivalent:@""];
    [m setTarget:action == @selector(terminate:) ? (id)NSApp : (id)self];
    return m;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSUserDefaults *defaults = [NSUserDefaults standardUserDefaults];
    NSArray *saved = [defaults arrayForKey:@"shown"];
    NSTimer *timer;
    int i, kind = -1;

    (void)note;
    sensors_open(&all);
    plain = [self styleWithFont:[NSFont menuFontOfSize:13] color:nil columns:YES];
    strong = [self styleWithFont:[NSFont boldSystemFontOfSize:11] color:[NSColor grayColor] columns:YES];
    alarm = [self styleWithFont:[NSFont menuFontOfSize:13] color:[NSColor redColor] columns:YES];
    bar = [self styleWithFont:[NSFont menuBarFontOfSize:0] color:nil columns:NO];
    barAlarm = [self styleWithFont:[NSFont menuBarFontOfSize:0] color:[NSColor redColor] columns:NO];

    rows = [[NSMutableArray alloc] init];
    shown = [[NSMutableArray alloc] init];
    menu = [[NSMenu alloc] initWithTitle:@"Sensors"];
    [menu setAutoenablesItems:NO];
    for (i = 0; i < all.count; i++) {
        const sensor *n = &all.list[i];
        NSString *key = [NSString stringWithUTF8String:n->key];
        NSMenuItem *m;
        if ((int)n->kind != kind) {
            NSString *text;
            if (kind >= 0)
                [menu addItem:[NSMenuItem separatorItem]];
            kind = n->kind;
            text = [titles[kind] stringByAppendingString:kind == FAN
                ? @"\tnow\tlowest\thighest\tasked for" : @"\tnow\tlowest\thighest"];
            m = [self addTitle:titles[kind] action:NULL];
            [m setAttributedTitle:[[[NSAttributedString alloc] initWithString:text
                                                                   attributes:strong] autorelease]];
            [m setEnabled:NO];
        }
        m = [self addTitle:[NSString stringWithUTF8String:n->name] action:@selector(toggle:)];
        [m setTag:i];
        [m setToolTip:@"Click to show this value in the menu bar, or to take it out"];
        [rows addObject:m];
        /* At first both processors' temperatures. */
        if (saved ? [saved containsObject:key] : n->kind == TEMPERATURE && n->limit > 0)
            [shown addObject:key];
    }
    if (!all.count)
        [[self addTitle:@"This Mac has no sensors this program can read" action:NULL] setEnabled:NO];
    [menu addItem:[NSMenuItem separatorItem]];
    [self addTitle:@"Start Lowest and Highest Again" action:@selector(restart:)];
    [self addTitle:@"Quit G5 Sensors" action:@selector(terminate:)];
    [menu setDelegate:self];

    item = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
    [item setHighlightMode:YES];
    [item setMenu:menu];
    [self update:nil];

    timer = [NSTimer timerWithTimeInterval:EVERY target:self selector:@selector(update:)
                                  userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSDefaultRunLoopMode];
    /* So that the values go on while the menu is open. */
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSEventTrackingRunLoopMode];
}

/* What the menu bar says, from the last reading, and the menu's lines as well
 * while somebody can see them. */
- (void)show:(BOOL)menuToo
{
    NSMutableAttributedString *title = [[[NSMutableAttributedString alloc] init] autorelease];
    int i;

    for (i = 0; i < all.count; i++) {
        const sensor *n = &all.list[i];
        NSMenuItem *m = [rows objectAtIndex:i];
        BOOL inBar = [shown containsObject:[NSString stringWithUTF8String:n->key]];
        BOOL hot = n->known && n->limit > 0 && n->now >= n->limit;
        char now[32], low[32], high[32], target[32] = "", line[200];
        NSString *text;

        if (menuToo) {
            NSAttributedString *row;
            snprintf(line, sizeof line, "%s\t-", n->name);
            if (n->kind == FAN && n->target >= 0)
                snprintf(target, sizeof target, n->percent ? "\t%.0f %%" : "\t%.0f rpm", n->target);
            if (n->known)
                snprintf(line, sizeof line, "%s\t%s\t%s\t%s%s", n->name,
                         sensors_format(n->kind, n->now, now, sizeof now),
                         sensors_format(n->kind, n->low, low, sizeof low),
                         sensors_format(n->kind, n->high, high, sizeof high), target);
            row = [[NSAttributedString alloc] initWithString:[NSString stringWithUTF8String:line]
                                                  attributes:hot ? alarm : plain];
            if (![[m attributedTitle] isEqualToAttributedString:row])
                [m setAttributedTitle:row];
            [row release];
            [m setState:inBar ? NSOnState : NSOffState];
        }
        if (inBar && n->known) {
            /* "A 54°": short, the menu has the rest. */
            text = n->kind == TEMPERATURE
                ? [NSString stringWithFormat:@"%s %.0f%C", n->brief, n->now, (unichar)0xb0]
                : [NSString stringWithFormat:@"%s %@", n->brief,
                   [NSString stringWithUTF8String:sensors_format(n->kind, n->now, now, sizeof now)]];
            if ([title length])
                text = [@"  " stringByAppendingString:text];
            [title appendAttributedString:[[[NSAttributedString alloc] initWithString:text
                attributes:hot ? barAlarm : bar] autorelease]];
        }
    }
    if (![title length])
        [title appendAttributedString:[[[NSAttributedString alloc] initWithString:@"Sensors"
                                                                       attributes:bar] autorelease]];
    if (![[item attributedTitle] isEqualToAttributedString:title])
        [item setAttributedTitle:title];
}

- (void)update:(NSTimer *)timer
{
    /* Without events the application's own pool would not be emptied. */
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    (void)timer;
    sensors_update(&all);
    /* The timer runs in this mode only while the menu is open. */
    [self show:[[[NSRunLoop currentRunLoop] currentMode] isEqualToString:NSEventTrackingRunLoopMode]];
    [pool release];
}

/* Called right before the menu opens. */
- (void)menuNeedsUpdate:(NSMenu *)opening
{
    (void)opening;
    [self show:YES];
}

- (void)toggle:(id)sender
{
    NSString *key = [NSString stringWithUTF8String:all.list[[sender tag]].key];
    if ([shown containsObject:key])
        [shown removeObject:key];
    else
        [shown addObject:key];
    [[NSUserDefaults standardUserDefaults] setObject:shown forKey:@"shown"];
    [self show:NO];
}

- (void)restart:(id)sender
{
    (void)sender;
    sensors_restart(&all);
}

@end

/* --print and --log: the same values without a window, for a terminal. */
static int print(double every)
{
    static sensors all;
    char now[32], target[40];
    int i;

    if (!sensors_open(&all)) {
        fprintf(stderr, "this Mac has no sensors this program can read\n");
        return 1;
    }
    if (every <= 0) {
        sensors_update(&all);
        for (i = 0; i < all.count; i++) {
            const sensor *n = &all.list[i];
            target[0] = 0;
            if (n->kind == FAN && n->target >= 0)
                snprintf(target, sizeof target, n->percent ? "  asked for %.0f %%" : "  asked for %.0f rpm",
                         n->target);
            if (n->limit > 0)
                snprintf(target, sizeof target, "  limit %.0f", n->limit);
            printf("%-13s %-26s %10s%s\n", [titles[n->kind] UTF8String], n->name,
                   n->known ? sensors_format(n->kind, n->now, now, sizeof now) : "-", target);
        }
    } else {
        printf("time");
        for (i = 0; i < all.count; i++)
            printf("\t%s, %s", [titles[all.list[i].kind] UTF8String], all.list[i].name);
        for (;;) {
            time_t t = time(NULL);
            sensors_update(&all);
            strftime(now, sizeof now, "%H:%M:%S", localtime(&t));
            printf("\n%s", now);
            for (i = 0; i < all.count; i++)
                printf("\t%.2f", all.list[i].now);
            fflush(stdout);
            usleep((useconds_t)(every * 1e6));
        }
    }
    sensors_close(&all);
    return 0;
}

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    SensorMenu *menu;

    if (argc > 1 && !strcmp(argv[1], "--print"))
        return print(0);
    if (argc > 1 && !strcmp(argv[1], "--log")) {
        double every = argc > 2 ? atof(argv[2]) : 0;
        return print(every >= 0.5 && every <= 3600 ? every : 5);
    }
    [NSApplication sharedApplication];
    menu = [[SensorMenu alloc] init];
    [NSApp setDelegate:menu];
    [pool release];
    pool = [[NSAutoreleasePool alloc] init];
    [NSApp run];
    [pool release];
    return 0;
}
