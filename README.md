<div align="center">

<img src="docs/banner_3ds.gif" width="400" alt="Themezer Browser banner: a teal 3DS opens and hearts, stars and notes pop out">

# Themezer Browser — 3DS Edition

**Browse thousands of 3DS themes, splashes and badges right on your 3DS, and install them with one press.**

An unofficial [themezer.net](https://themezer.net/3ds) app for the Nintendo 3DS / 2DS family.
Everything you download shows up straight away in **Anemone3DS**.

[**Download the latest release**](../../releases/latest) · [How to install](#-installing) · [How to use](#-how-to-use) · [FAQ](#-faq)

<a href="https://www.patreon.com/ronokopl"><img src="https://img.shields.io/badge/Support%20me%20on-Patreon-FF424D?style=for-the-badge&logo=patreon&logoColor=white" alt="Support me on Patreon"></a>

</div>

---

## ✨ What it can do

| | |
|---|---|
| 🎨 **Browse everything** | Themes, splash screens and badge sets, with the same filters as the website: sort, tags, colours, BGM, custom sounds, layout types and more. Tap a filter to see all its choices at once, pick several tags together and search every tag on Themezer (adult tags too when your account shows adult content). |
| ⬇️ **Download queue** | Pick as many items as you like. They download one after another with a progress bar, so each one gets full speed. |
| 🎵 **Hear before you install** | Play a theme's **background music** and try its **sound effects** (cursor, opening apps, folders…) before downloading. |
| 🖼️ **Full-screen preview** | See any theme exactly as it looks on both screens. |
| ❤️ **Favorites & history** | Save themes for later, and see (or delete) everything you've downloaded. |
| 🏅 **Badges on your HOME Menu** | *(Experimental)* Put downloaded badge sets directly on your HOME Menu, with an automatic backup. |
| 🌈 **Make it yours** | 9 colour themes for the app itself and 3 styles of UI sounds. |
| 🔄 **Updates itself** | Get new versions straight from GitHub inside the app. |
| ⚡ **Fast** | The picture you're looking at loads first, and the next pages load in the background so you can keep browsing. |

## 📸 Screenshots

<table>
<tr>
<td align="center"><img src="docs/screenshots/browse_sel.png" width="200"><br><sub>Browse with a big preview</sub></td>
<td align="center"><img src="docs/screenshots/detail.png" width="200"><br><sub>Theme details, BGM playing</sub></td>
<td align="center"><img src="docs/screenshots/sfx.png" width="200"><br><sub>Try the theme's sounds</sub></td>
<td align="center"><img src="docs/screenshots/full.png" width="200"><br><sub>Full-screen preview</sub></td>
</tr>
<tr>
<td align="center"><img src="docs/screenshots/queue_mid.png" width="200"><br><sub>Download queue</sub></td>
<td align="center"><img src="docs/screenshots/splashes_popular.png" width="200"><br><sub>Most-downloaded splash screens</sub></td>
<td align="center"><img src="docs/screenshots/history_popular.png" width="200"><br><sub>Your downloads</sub></td>
<td align="center"><img src="docs/screenshots/menu_theme.png" width="200"><br><sub>Menu with the Sakura colours</sub></td>
</tr>
</table>

## 📥 Installing

You need a 3DS with custom firmware (Luma3DS) and **[Anemone3DS](https://github.com/astronautlevel2/Anemone3DS)** to apply what you download.

**Option A: CIA (recommended, shows up on your HOME Menu)**
1. Download **`ThemezerBrowser.cia`** from the [latest release](../../releases/latest).
2. Copy it to your SD card (for example into a `cias` folder).
3. On your 3DS, open **FBI** → **SD** → find the file → **Install CIA**.

**Option B: Homebrew Launcher**
Copy **`ThemezerBrowser.3dsx`** into the `/3ds/` folder on your SD card and open it from the Homebrew Launcher.

**Option C: Universal Updater**
In Universal Updater go to **Settings → Select UniStore → Add new → Add with keyboard** and enter:
```
https://raw.githubusercontent.com/ronokopl/ThemezerBrowser-3DS/main/themezer.unistore
```
Then find *Themezer Browser* in that store and install it. Updates show up there automatically.

### Updating

The app updates itself: in the menu (**START**) tap the orange **Updates** button in the top right (or press **Y**), then **Download & install** and **Restart the app now**.
It checks GitHub when it starts and tells you when a new version is out. No FTP or FBI needed.

## 🕹️ How to use

1. **Browse.** Use the tabs at the top for Themes, Splashes and Badge Sets. Move with the D-pad or tap a card.
2. **Look closer.** Press **A** (or tap the selected card) to open its details. Listen to the BGM with **Y**, try the sounds with **L**, or see it full screen with **R**.
3. **Download.** Press **A** on the details page. The item joins the queue, and you can keep browsing.
4. **Apply it.** Open **Anemone3DS**. Your new themes, splashes and badges are already in its lists.

### Controls

| Button | Browsing | Details page |
|:---:|---|---|
| **D-pad / touch** | Move around | Use the buttons |
| **A** | Open details | Download |
| **B** | Filters | Back |
| **X** | Favorite | Favorite |
| **Y** | Search | Play / stop BGM |
| **L / R** | Previous / next page | Theme sounds / full preview |
| **ZL / ZR** | Switch tab | |
| **START** | Menu & settings | Menu & settings |
| **SELECT** | Download queue | |

### Where things are saved

| What | Where on the SD card |
|---|---|
| Themes | `/Themes/<name> (Themezer-ID).zip` |
| Splash screens | `/Splashes/<name> (Themezer-ID).zip` |
| Badge sets | `/Badges/<set name>/` (one folder per set) |

### Seeing NSFW items (optional)

Themezer hides adult content unless you're logged in, and its login has a captcha a 3DS can't solve. So you log in once on your phone or PC and send the login to your 3DS:

1. Open **Menu → Account / NSFW login** on your 3DS. It shows a **QR code** and an address like `http://192.168.x.x:8080`.
   That's your own 3DS's address on your home Wi-Fi, so it's different for everyone.
2. Scan the QR code (or type the address, with `http://`) on a phone or PC **on the same Wi-Fi**. The page that opens walks you through it:
   log in on themezer.net, copy the `connect.sid` cookie (PC: press F12 → *Application* / *Storage* → *Cookies*), and paste it in.
3. Done. Your 3DS stays logged in. You can log out from the same screen at any time.

> **Phones:** iPhone browsers can't show cookies, so use a PC for this one-time step. On Android, Kiwi Browser (has F12 tools) or Firefox with the *Cookie-Editor* add-on work.
> You can also type the `connect.sid` value straight into the 3DS keyboard.

### Putting badges on your HOME Menu (experimental)

Anemone3DS can already install badges from `/Badges/`. If you prefer, this app can do it too:
**Menu → Install badges to HOME Menu → press Install twice.** Your current badges are backed up first
(to `/3ds/ThemezerBrowser/badge_backup/`), and **Restore original badges** on the same screen puts them back.
Restart your 3DS to see the badges.

## 🧪 Experimental: Themezer + Plaza

<img src="docs/banner_3ds_experimental.gif" width="320" align="right" alt="Experimental banner: a purple 3DS">

A separate app, **`ThemezerPlaza.cia`**, that adds **[Theme Plaza](https://themeplaza.art)** as a second source,
so even more themes are in one place. It installs **next to** the normal app (purple banner, marked *Experimental*),
so you can keep both.

- Tap the **TZ / Plaza** button next to the tabs to switch between sites.
- Everything works the same: preview, BGM, full-screen preview, favorites and the download queue.
- Tap **Top / Liked / New** (the Filter button) to sort Theme Plaza by **Most downloaded** (the default), **Most liked** or **Newest**. Theme Plaza's app API can only list newest first, so the two top lists are a saved snapshot of the website's top 500 ([`plaza_top.json`](plaza_top.json)), refreshed now and then. Searching always shows live results. Theme Plaza sound effects can't be previewed.
- Theme Plaza limits how fast apps can load things. If you browse very quickly, the app pauses for a moment and tells you.

<br clear="right">

<table>
<tr>
<td align="center"><img src="docs/screenshots/plaza_top.png" width="200"><br><sub>Theme Plaza, most downloaded</sub></td>
<td align="center"><img src="docs/screenshots/plaza_full.png" width="200"><br><sub>Theme Plaza full preview</sub></td>
</tr>
</table>

## ❓ FAQ

**My downloads don't show up in Anemone3DS.**
Make sure you're on a recent Anemone3DS, and that the files are in `/Themes/`, `/Splashes/` or `/Badges/` on the SD card. You can check the exact path in **Menu → Downloaded / installed**.

**It says "Couldn't load" or nothing appears.**
Check that your 3DS is connected to the internet. Press **A** to try again.

**Can I log in with Google, or on the 3DS itself?**
Not directly. Themezer's login needs a captcha that the 3DS browser can't handle, so the app uses the one-time pairing described above.

**The pairing page won't open on my phone.**
Make sure the phone is on the same Wi-Fi as the 3DS (not mobile data or a guest network), type `http://` in front of the address, and keep the Account screen open on the 3DS.

**The badge install went wrong!**
Open **Menu → Install badges to HOME Menu → Restore original badges**, then restart.

**How do I change the look or the sounds?**
In the menu (**START**): *App theme*, *UI sound style*, *UI sounds* and *Auto-play BGM*.

## ❤️ Support

If you enjoy the app, you can support its development on **[Patreon](https://www.patreon.com/ronokopl)**. It's also in the app under **Menu → Support me on Patreon** (with a QR code for your phone).

<a href="https://www.patreon.com/ronokopl"><img src="https://img.shields.io/badge/Support%20me%20on-Patreon-FF424D?style=for-the-badge&logo=patreon&logoColor=white" alt="Support me on Patreon"></a>

## 🛠️ Building it yourself

<details>
<summary>For developers</summary>

Needs devkitPro (devkitARM, libctru, citro2d/citro3d) and these portlibs:
`3ds-curl 3ds-mbedtls 3ds-jansson 3ds-libjpeg-turbo 3ds-libpng 3ds-zlib 3ds-minizip 3ds-libvorbisidec 3ds-libogg`,
plus `makerom` and `bannertool` (paths at the top of `build.sh`).

```sh
./build.sh                 # ThemezerBrowser.3dsx + ThemezerBrowser.cia
./build.sh 3dsx            # only the .3dsx
FLAVOR=plaza ./build.sh    # experimental Themezer + Plaza build (ThemezerPlaza.cia)
```

- Icon, flat banner and banner jingles: `python assets/make_art.py <song>`. There are 13 jingles (chiptune, chill, shop, lofi, arcade, dreamy, funk, kawaii, synthwave, orchestral, tropical, space, jazzy); the chosen one becomes `assets/banner.wav`.
- Animated 3D banners (Blender + [pycgfx](https://github.com/skyfloogle/pycgfx)): `python tools/gen_banner_3ds.py` and `python tools/gen_banner_3ds.py --plaza`.

</details>

---

<div align="center">
<sub>Unofficial fan-made homebrew, not affiliated with Themezer, Theme Plaza or Nintendo.
All themes, splashes and badges belong to their creators.</sub>
</div>
