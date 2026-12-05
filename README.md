# Themezer Browser for 3DS

A homebrew app for the Nintendo 3DS that browses the 3DS section of [themezer.net](https://themezer.net/3ds)
(themes, splashes and badge sets) and downloads them so they show up in **Anemone3DS**.

There is also an **experimental build, "Themezer + Plaza"**, that adds [Theme Plaza](https://themeplaza.art)
as a second source. It installs as a separate app next to the normal one.

Unofficial; not affiliated with Themezer or Theme Plaza. All content belongs to its creators.

## Features

- Browse themes, splashes and badge sets with the site's filters (sort, tags, colours, features, layout types).
- Download queue with progress: downloads run one after another.
  - Themes → `sdmc:/Themes/`, splashes → `sdmc:/Splashes/` (zips, for Anemone3DS)
  - Badge sets → `sdmc:/Badges/<set name>/` (one folder per set, so Anemone3DS's "install badges" makes one set each)
- Theme previews: big preview, full-screen top + bottom preview, **BGM preview**, and **theme sound effects**
  (cursor, launch app, folder sounds… straight from the theme's data).
- Favorites and a download history (with delete from SD).
- NSFW items after a one-time login: the app shows a LAN page where you paste your Themezer session from a phone or PC.
- 9 app colour themes, 3 UI sound styles.
- Fast browsing: pictures are cached in memory, the selected item's preview loads first on its own connection,
  and the next 5 pages are prefetched while nothing else is loading.
- **Experimental:** *Install badges to HOME Menu* (Menu → Install badges): writes every set in `sdmc:/Badges/`
  into the HOME Menu badge data, like Anemone3DS does. Your original badges are backed up to
  `sdmc:/3ds/ThemezerBrowser/badge_backup/` first and can be restored from the same screen. Restart afterwards.

## Controls

| | Browse | Details |
|---|---|---|
| D-pad / touch | move | |
| A | open | download |
| L / R | page | theme sounds / full preview |
| ZL / ZR | switch tab | |
| X | favorite | favorite |
| Y | search | play BGM |
| B | filters | back |
| START | menu & settings | menu |
| SELECT | download queue | |

## Building

Needs devkitPro (devkitARM, libctru, citro2d/citro3d) and the portlibs
`3ds-curl 3ds-mbedtls 3ds-jansson 3ds-libjpeg-turbo 3ds-libpng 3ds-zlib 3ds-minizip 3ds-libvorbisidec 3ds-libogg`,
plus `makerom` and `bannertool` (paths at the top of `build.sh`).

```sh
./build.sh                 # ThemezerBrowser.3dsx + ThemezerBrowser.cia
./build.sh 3dsx            # only the .3dsx
FLAVOR=plaza ./build.sh    # experimental Themezer + Plaza build (ThemezerPlaza.cia)
```

Art and sound: `python assets/make_art.py <song>` makes the icon, banner pictures and the 13 banner jingles
(chiptune, chill, shop, lofi, arcade, dreamy, funk, kawaii, synthwave, orchestral, tropical, space, jazzy) and copies
the chosen one to `assets/banner.wav`. The animated 3D banner (a 3DS opening up with hearts, stars and notes
puffing out) is made with Blender + [pycgfx](https://github.com/skyfloogle/pycgfx): `python tools/gen_banner_3ds.py`.

## Universal Updater

`themezer.unistore` in this repo is a ready UniStore for both builds. It downloads the files from this repo's
GitHub Releases, so it only works once the repo (or at least the releases and the .unistore file) is **public**.
Add it on the 3DS in Universal Updater: Settings → *Select UniStore* → *Add new* → *Add with keyboard*, and enter
`https://raw.githubusercontent.com/ronokopl/ThemezerBrowser-3DS/main/themezer.unistore`.

Made with help from an AI assistant (Claude).
