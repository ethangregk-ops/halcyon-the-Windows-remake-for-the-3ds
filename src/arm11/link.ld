OUTPUT_ARCH(arm)
ENTRY(_start)
MEMORY {
    AXI   (rwx) : ORIGIN = 0x1FF80000, LENGTH = 0x0006C000
    FCODE (rx)  : ORIGIN = 0x21100000, LENGTH = 0x00300000   /* a FIRM section of its own (see Makefile) */
    JCODE (rwx) : ORIGIN = 0x2F000000, LENGTH = 0x00200000   /* New 3DS: extra memory */
    FCRAM (rw)  : ORIGIN = 0x20100000, LENGTH = 0x00F00000
}
/* Files whose code and constants live in FCRAM: programs, page layout, picture and certificate
 * code - not the per-frame hot paths. */
SECTIONS {
    /* The engine for modern pages' scripts. It is loaded right after .fcode, into what is plat_heap later; main.c moves it to
     * its place when the console starts, if the console has that memory. Nothing in it may be called otherwise. */
    .jcode  : AT(__fcode_end) { __jcode = .; page_scripts = .; *qjs/*.o(.text* .rodata* .data*) *jlibc.o(.text* .rodata* .data*) *webjs_page.o(.text* .rodata* .data*) *hjs.o(.text* .rodata* .data*) *hstore.o(.text* .rodata* .data*) *hpiano.o(.text* .rodata* .data*) *libm.a:*(.text* .rodata* .data*) . = ALIGN(32); __jcode_end = .; } > JCODE
    /* its variables that start at 0, there as well (main.c clears them) */
    .jbss (NOLOAD) : { . = ALIGN(16); __jbss = .; *qjs/*.o(.bss* COMMON) *jlibc.o(.bss* COMMON) *hjs.o(.bss* COMMON) *hstore.o(.bss* COMMON) *hpiano.o(.bss* COMMON) . = ALIGN(4); __jbss_end = .; } > JCODE
    .text   : { *(.text.start) *(EXCLUDE_FILE(*apps.o *sites.o *html.o *page.o *video.o *flv.o *js.o *webjs.o *x509.o *pk.o *roots.o *image.o *webp.o *svg.o *inflate.o *fat.o *icons.o *hsys.o *wpa.o *wififw.o *sound.o *chess.o *reversi.o *calendar.o *clocktools.o *news.o *weather.o *help.o *abacus.o *mail.o *radio.o *camera_app.o *wiki.o *maps.o *update.o *themes.o *youtube.o *mp4.o *css.o *dom.o *books.o *manga.o *chat.o *music.o *text.o) .text*) } > AXI
    .rodata : { *(EXCLUDE_FILE(*apps.o *sites.o *html.o *page.o *video.o *flv.o *js.o *webjs.o *x509.o *pk.o *roots.o *image.o *webp.o *svg.o *inflate.o *fat.o *icons.o *hsys.o *wpa.o *wififw.o *sound.o *chess.o *reversi.o *calendar.o *clocktools.o *news.o *weather.o *help.o *abacus.o *mail.o *radio.o *camera_app.o *wiki.o *maps.o *update.o *themes.o *youtube.o *mp4.o *css.o *dom.o *books.o *manga.o *chat.o *music.o *text.o) .rodata*) } > AXI
    .data   : { *(.data*) . = ALIGN(4); } > AXI
    .fcode  : { *apps.o(.text* .rodata*) *sites.o(.text* .rodata*) *html.o(.text* .rodata*) *page.o(.text* .rodata*) *video.o(.text* .rodata*)
                *flv.o(.text* .rodata*) *js.o(.text* .rodata*) *webjs.o(.text* .rodata*) *x509.o(.text* .rodata*) *pk.o(.text* .rodata*)
                *roots.o(.text* .rodata*) *image.o(.text* .rodata*) *webp.o(.text* .rodata*) *svg.o(.text* .rodata*) *inflate.o(.text* .rodata*)
                *fat.o(.text* .rodata*) *icons.o(.text* .rodata*) *hsys.o(.text* .rodata*) *wpa.o(.text* .rodata*)
                *wififw.o(.text* .rodata*) *sound.o(.text* .rodata*)
                *chess.o(.text* .rodata*) *reversi.o(.text* .rodata*) *calendar.o(.text* .rodata*) *clocktools.o(.text* .rodata*) *news.o(.text* .rodata*) *weather.o(.text* .rodata*) *help.o(.text* .rodata*) *abacus.o(.text* .rodata*) *mail.o(.text* .rodata*) *radio.o(.text* .rodata*) *camera_app.o(.text* .rodata*) *wiki.o(.text* .rodata*) *maps.o(.text* .rodata*) *update.o(.text* .rodata*) *themes.o(.text* .rodata*) *youtube.o(.text* .rodata*) *mp4.o(.text* .rodata*) *css.o(.text* .rodata*) *dom.o(.text* .rodata*) *books.o(.text* .rodata*) *manga.o(.text* .rodata*) *chat.o(.text* .rodata*) *music.o(.text* .rodata*) *text.o(.text* .rodata*) . = ALIGN(32); __fcode_end = .; } > FCODE
    ASSERT(__fcode_end <= 0x21200000, ".fcode is full: it would reach into plat_heap")
    __jcode_from = LOADADDR(.jcode);
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
    .bss (NOLOAD) : { . = ALIGN(16); __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > FCRAM
    __stack_top = 0x1FFF8000;   /* 48 KiB stack above the image */
}
