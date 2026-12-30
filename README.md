# <img src="docs/icon.png" width="64" alt=""> Easel

A full-screen slideshow for compact Macs: 1-bit pictures at the Mac's own 512 × 342, slow
transitions, and nothing else on the screen. Put it on a shelf, switch it on, and leave it.

![Four pictures as Easel shows them, one part way through a transition](docs/screenshots.png)

- Runs on System 6 and 7, on anything from a Mac Plus up. One 180K application.
- Shows MacPaint and PICT files, whatever their type codes say, and seven pictures of its own if it
  has none.
- Dither, noise, wipe, blinds and iris transitions. Big pictures scroll, or can be scaled to fit.
- Can copy its pictures from a folder on an FTP server each time it starts, if the Mac has MacTCP.
- Comes with a converter that turns ordinary images into 1-bit pictures.

It has been used on a real SE/30 with System 6 and 7.1, FTP sync included, and tested in emulation on
a Mac Plus and SE/30 with System 6.0.8. An earlier version, without the sync, was tested in emulation
on 7.5.3.

## Using it

    Easel
    Images          a folder of MacPaint and PICT files, beside Easel
    easel.cfg       settings, if you want to change them

Only Easel itself is needed. With no `Images` folder it shows any pictures beside itself, and if it
finds none at all, the ones built in.

| Key | |
|---|---|
| Space, Return, → | next picture |
| ← | previous picture |
| P | pause |
| S | sync with the FTP server now |
| Esc, Q, ⌘-. or a click | quit |

To start it when the Mac starts: on System 6, select Easel and choose Special > Set Startup; on
System 7, put an alias to it in Startup Items.

### Settings

[`easel.cfg`](easel.cfg) lists them all, with their default values: how long each picture stays, the
transition, the order, and what to do with pictures that aren't the size of the screen:

| `size=` | |
|---|---|
| `scroll` | own size, moving along or down the ones that are too big |
| `center` | own size, showing the middle |
| `fit` | scaled to show all of it, with black in the space left over |
| `stretch` | scaled to fill the screen |

Scaling a picture that has already been dithered blurs it a little; converting the original again is
better. It delays the first picture by two or three seconds on an SE/30, and about ten on a Plus.

An `easel.cfg` beside Easel is used *instead of* the settings built into it.

### Pictures from an FTP server

Give the address of a server in `easel.cfg` and Easel makes `Images` match a folder there each time
it starts. The show carries on meanwhile, above a thin status bar. It needs MacTCP, or a stand-in for
it such as [MoofTCP](https://github.com/matthewmrichter/mooftcp).

    server=192.168.1.20         a number, not a name; :port if it isn't 21
    user=easel
    password=test
    folder=/pictures

Files are fetched if they are new, or if their size or date has changed. **Pictures that aren't on the
server are deleted from `Images`**, with these limits:

- Only the `Images` folder beside Easel is ever touched.
- Nothing is deleted if the server can't be reached, if the listing is cut short or has a line that
  makes no sense, or if the folder on the server is empty.
- Files that aren't pictures, and that Easel didn't fetch, are left alone.
- A download takes its real name only once it is complete; until then the old version stays.

FTP sends the password unencrypted, so keep this to a network you trust. Subfolders, names starting
with `.` and files over 2 MB are ignored, and names that HFS can't hold are altered. The limit is 1000
files. `python3 test/ftpd.py FOLDER` is a small read-only server to try it with (user `easel`, password
`test`, port 2121).

## Making pictures

    python3 mkpic.py -o out --preview photo.jpg

This crops, dithers and writes a MacPaint file. `--help` lists the rest, including `--fit tall` and
`--fit wide` for pictures that scroll. It needs Python 3 and the gdk-pixbuf library
(`libgdk-pixbuf-2.0-0` on Debian and Ubuntu), but no Python packages.

## Building

With Docker, on Linux, macOS or WSL:

    ./build.sh

This uses the [Retro68](https://github.com/autc04/Retro68) cross-compiler's own image (about 5.6 GB, fetched
the first time) and leaves in `dist/`:

- `Easel.bin`: the application, as MacBinary. Send it to the Mac by FTP or similar; Fetch, or StuffIt
  Expander, will unpack it.
- `Easel.img`: a 1.44 MB floppy with the application and `easel.cfg`. Write it raw to a high-density disk,
  for example with `dd` on Linux.

If you have Retro68 already, `RETRO68=/path/to/Retro68-build/toolchain ./build.sh` uses that instead.

The pictures in `bundled/` and the settings in `easel.cfg` are built into the application. To build in
settings of your own, such as a server's address, put them in `floppy/easel.cfg`: it is used instead if it
exists, and git ignores it. Remember that anything built in, a password included, can be read
by whoever has the application.

### Tests

    python3 test/verify.py          decoders, transitions, settings and scaling
    python3 test/verify_sync.py     the FTP sync, against a server that misbehaves in 34 ways

These run natively, and need gcc and gdk-pixbuf. Everything that can be is plain C in the `easel_*.h` headers, so that it
can be tested this way; `easel.c`, `easel_store.h` and `easel_tcp.h` are the parts that need a Mac.

## Licence

[MIT](LICENSE) for the code. The bundled pictures are in the public domain: see
[samples/SOURCES.md](samples/SOURCES.md). Applications built with Retro68 include parts of its
runtime libraries, which have [their own terms](https://github.com/autc04/Retro68#license).
