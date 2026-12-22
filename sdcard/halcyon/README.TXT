Halcyon's folder on the SD card
===============================

Put this "halcyon" folder in the top level of your SD card (next to "luma"),
so the card has  SD:/halcyon/README.TXT  and  SD:/halcyon/wallpapers/ .

Halcyon keeps its own files here. It makes them itself as you use it:

  LOOK.CFG       your look: wallpaper, colours, name (System > Look)
  WIFI.CFG       the Wi-Fi network you joined. It holds the network key
                 made from your password - keep your SD card private.
  BOOKMARK.TXT   Web's bookmarks
  COOKIES.TXT    Web's sign-ins. Keep your SD card private.
  PROXY.CFG      Web's proxies (Protoweb)
  MAIL.CFG       Inbox's email account. It holds your password or Google
                 sign-in - keep your SD card private.

GMAIL-SETUP.HTML Open this on a computer to read Gmail in Inbox without an
                 app password (Google sign-in). It makes MAIL.CFG for you.

wallpapers/      Pictures for System > Look > Picture. Add your own PNG or
                 JPG files here (400 x 240 looks best). After adding some
                 while Halcyon is running, tap Rescan.

icons/          Your own icons. Name a picture after a program and it
                 replaces that program's icon (restart Halcyon to see it):
                   SYSTEM  FILES  NOTES (or INBOX)  ABACUS  SKETCH  SWEEPER  WEB
                   VIDEO  NETWORK  MUSIC  SOLITAIRE  PINBALL  RECORDER
                   CALENDAR  PICTURES  HELP  WELCOME  WEATHER  CAMERA
                   REVERSI  NEWS  RADIO  PODCASTS  CHESS  WIKIPEDIA  MAPS
                   THEMES  CHAT  BOOKS  UPDATES
                   RECYCLE (empty bin)  RECYCLEF (full bin)
                   START (the Start button: pick "Your picture" in
                          System > Screens)
                 .ICO, .PNG, .BMP, .GIF or .JPG. 32 x 32 looks best;
                 .ICO and PNG transparency is kept. In a .BMP the colour
                 of the top-left corner is see-through.

screens/         Pictures for the startup and shutdown screens. Choose them
                 in System > Screens. 400 x 240 fits the top screen.

screensavers/    Animated GIFs for screen savers. Choose one in
                 System > Screens > Saver, and how long to wait.

sounds/          Your own sounds: WAV files named
                   STARTUP  SHUTDOWN  DING  ERROR  CLICK
                   OPEN  CLOSE  MINIMIZE  TADA
                 Any PCM WAV: 8 or 16 bit, mono or stereo.

  BOOT.RAW,      ready-to-show copies of your startup and shutdown pictures
  SHUT.RAW       (made by Halcyon; safe to delete - they are made again)

  CALENDAR.TXT   your Calendar notes
  PINBALL.HI     Pinball's high scores

  RECYCLE.TXT    the Recycle Bin's list. Deleted things stay on the card,
                 hidden, until you empty the bin.

  RADIO.TXT      Radio's stations      PODCASTS.TXT  your podcasts
  PODPOS.TXT     where you are in each podcast episode
  NEWS.TXT       News's feeds          MAPS.CFG      where Maps was looking
  maps/          the map squares Maps has shown (they work without Wi-Fi;
                 safe to delete to free space)
  MEDIA.CFG      Media Player's settings
  MUSPOS.TXT     where you are in podcasts and other long files
  BOOKPOS.TXT    your page in each book
  books/         books made ready to read (safe to delete)
  CHAT.CFG       Chat's nickname, room, and the people you ignore

themes/          Your own themes, a folder each: THEME.TXT (made by Themes >
                 Save mine), and if you like a picture, icons/ and sounds/.

skins/           Media Player skins: NAME.TXT with two lines,
                   name=My skin
                   colors=RRGGBB,RRGGBB,... (ten: body top, body bottom,
                     edge, display, text, dim text, button top, button
                     bottom, button marks, bars)

Outside this folder Halcyon also makes /Podcasts (saved episodes), /Music
(put MP3, M4A, AAC or WAV files here), /Playlists, /Books (EPUB, TXT), /Notes, /Pictures (camera photos) and /Recordings.

Your Wi-Fi chip's firmware (the NWM file you dumped with GodMode9, a .app
file) can also go in this folder.

If these files are already in the top folder of your card (from before
you had this folder), Halcyon still finds them there; new saves go here.
You can move them in here with a computer if you like.
