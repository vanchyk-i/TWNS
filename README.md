# TWNS

[Українська](#українська) · [English](#english)

## Українська

TWNS це неофіційний Twitch-клієнт для Nintendo Switch (homebrew) з інтерфейсом, як у телевізійних застосунках. Інтерфейс українською та англійською.

### Керування

Першочергово TWNS розроблявся під сенсорний екран і керування від'єднаним Joy-Con (вказівник, що рухається за рухом руки). З контролером і під'єднаними Joy-Con працюють лише базові речі. Повна підтримка всіх функцій, можливо, з'явиться пізніше.

### Функції

**Перегляд**

- прямі трансляції, записи й кліпи з апаратним декодуванням
- вибір якості до 1080p60 і режим «лише звук»
- швидкість запису від 0,25× до 4×
- низька та звичайна затримка, як у вебверсії Twitch
- перемотка прямого ефіру, якщо стример зберігає запис
- перехід за рейдом на інший канал
- перезапуск стріму, повторні спроби після обриву
- окремі налаштування чату, якості, звуку та Joy-Con для ручного режиму й док-станції

**Від'єднаний Joy-Con**

- вказівник, що рухається за кистю: натискання, прокручування стіком, перетягування
- правий і лівий Joy-Con, перехід між ними під час роботи
- навчання під вашу руку за дві короткі вправи
- чутливість, тремтіння руки, згладжування, зупинка на краю екрана

**Звук**

- лімітер, компресор, еквалайзер
- у портативному режимі звук налаштований для найкращого звучання саме в цьому режимі
- у док-станції звук стандартний, без змін
- свої налаштування звуку для навушників

**Чат**

- читання і надсилання повідомлень, відповіді та ланцюжки відповідей
- чат біля відео або поверх нього, з налаштуванням розміру, місця й шрифту
- поверх відео: розмиття й затемнення фону, контур і підкладка тексту
- історія чату, чат записів
- емоути Twitch і 7TV (зокрема анімовані), емодзі, значки, кольорові ніки, Bits, GIF
- сповіщення про підписки, подарунки, рейди й серії
- меню повідомлення та картка користувача
- правила каналу

**Бали й нагороди** (потрібен другий, телевізійний вхід)

- баланс і отримання нагород, зокрема з текстом
- автоматичне забирання бонусної скриньки
- серія переглядів, поширення серії та річниці підписки

**Пошук і навігація**

- Головна, Підписки, Огляд, Пошук, сторінки категорій і каналів; списки гортаються до кінця
- ряд стрімів вибраною мовою
- кнопка «Стежити» на сторінці каналу (потрібен телевізійний вхід)
- пошук із підказками під час писання
- сортування трансляцій, зокрема за вашими переглядами
- фільтр трансляцій за тегами: утримуйте картку, щоб приховати її теги

**Клавіатура та інтерфейс**

- власна клавіатура з українською та англійською розкладками, панеллю емоутів, улюбленими наборами й вібрацією (можна ввімкнути системну)
- українська та англійська мова інтерфейсу
- підказки кнопок, сторінка «Керування», коротке навчання
- вхід кодом або QR-кодом
- оновлення з самої програми

### Вимоги

- Nintendo Switch з кастомною прошивкою та Homebrew Menu
- обліковий запис Twitch

### Встановлення

1. Завантажте zip-архів останньої версії з розділу [Releases](https://github.com/vanchyk-i/TWNS/releases).
2. Розпакуйте його в корінь картки пам'яті. Програма опиниться в `/switch/TWNS/`.
3. Запустіть TWNS у режимі повної пам'яті: через форвардер або з Homebrew Menu, відкритого утриманням R під час запуску будь-якої гри.
4. Виберіть мову та увійдіть: відкрийте twitch.tv/activate і введіть код з екрана або відскануйте QR-код.

Запуск з Альбому (applet mode) не рекомендується: програма отримує значно менше пам'яті та мережевих з'єднань і може працювати нестабільно.

Налаштування та вхід зберігаються в `/config/TWNS` на картці.

### Оновлення

Під час запуску TWNS перевіряє, чи є нова версія, і пропонує оновитися. Перевірити вручну: «Опції», «Про програму». Можна також замінити `TWNS.nro` на картці, налаштування збережуться.

### Автори

[vanchyk-i](https://github.com/vanchyk-i): задум, рішення, перевірка на консолі. Claude (Anthropic): код.

### Ліцензії та подяки

Код TWNS поширюється за ліцензією [GPL-3.0](LICENSE). Це означає, що програму можна вільно використовувати, змінювати й поширювати. Хто поширює її чи свою змінену версію, мусить відкрити її код під тією самою ліцензією. Гарантій немає.

| Що | Ліцензія |
|---|---|
| [borealis](https://github.com/xfangfang/borealis), бібліотека інтерфейсу (зі змінами, позначеними «TWNS») | Apache-2.0 |
| [twiNX](https://github.com/DomazinUS/twiNX) від HiroshiYamauchi: патчі FFmpeg і mpv для апаратного декодування на Switch, частина виправлень borealis | GPL-3.0 |
| [mpv](https://mpv.io) 0.36, відтворення (з патчами з `scripts/switch/mpv`) | GPL-2.0 або новіша |
| [FFmpeg](https://ffmpeg.org) 7.1, зібраний з `--enable-gpl` (з патчами з `scripts/switch/ffmpeg-libnx`) | GPL-2.0 або новіша |
| [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library), Project Nayuki | MIT |
| [Twemoji](https://github.com/jdecked/twemoji), графіка емодзі | CC-BY 4.0 |
| Шрифти Noto Sans і Noto Emoji | SIL OFL 1.1 |
| Шрифт DejaVu Sans | ліцензія DejaVu / Bitstream Vera |
| Material Icons | Apache-2.0 |

### Відмова від відповідальності

TWNS не пов'язаний з Twitch чи Nintendo і не схвалений ними. Twitch є торговою маркою Twitch Interactive, Inc. Частина функцій використовує внутрішній API Twitch, тому вони можуть перестати працювати без попередження.

### Відомі проблеми

- TWNS не перевіряє сертифікати серверів, з якими з'єднується. У чужій мережі хтось міг би перехопити з'єднання й отримати доступ до вашого входу у Twitch або підмінити оновлення. Користуйтеся програмою лише в мережах, яким довіряєте: вдома або через точку доступу власного телефона, а не через відкритий Wi-Fi.
- Зрідка мережеві служби консолі збоять, і відео чи чат зупиняються. Якщо не допоможе вийти з плеєра й відкрити стрім знову, перезапустіть консоль.

Ми працюємо над цим. Про інші проблеми пишіть в [Issues](https://github.com/vanchyk-i/TWNS/issues).

## English

TWNS is an unofficial Twitch client for Nintendo Switch homebrew with a TV-style interface. The interface is in Ukrainian or English.

### Controls

TWNS was built for the touchscreen and a detached Joy-Con first (a pointer that follows the movement of your hand). A controller and attached Joy-Con have only basic support. Full support for every feature may come later.

### Features

**Watching**

- live streams, recordings and clips with hardware decoding
- quality up to 1080p60 and an audio-only mode
- recording speed from 0.25× to 4×
- low and normal latency, like on the Twitch website
- rewinding a live stream when the streamer saves recordings
- following a raid to another channel
- stream restart, automatic retries after a dropped connection
- separate chat, quality, sound and Joy-Con settings for handheld and docked mode

**Detached Joy-Con**

- a pointer that follows your wrist: pressing, scrolling with the stick, dragging
- right or left Joy-Con, switching between them at any time
- two short exercises that teach the pointer your hand
- sensitivity, hand tremor, smoothing, stopping at the screen edge

**Sound**

- limiter, compressor, equalizer
- handheld sound is tuned to sound best in handheld mode
- docked sound is standard, unchanged
- separate sound settings for headphones

**Chat**

- reading and sending messages, replies and reply threads
- chat beside the video or over it, with adjustable size, position and font
- over the video: background blur and dimming, text outline and backing
- chat history, chat on recordings
- Twitch and 7TV emotes (including animated), emoji, badges, name colors, Bits, GIFs
- notices for subscriptions, gifts, raids and streaks
- message menu and user card
- channel rules

**Channel points and rewards** (needs a second, TV sign-in)

- balance and redeeming rewards, including ones with text
- automatic bonus chest claim
- watch streak, sharing a streak or a subscription anniversary

**Finding streams**

- Home, Following, Browse, Search, category and channel pages; lists scroll to their very end
- a row of streams in the language you choose
- a Follow button on channel pages (needs the TV sign-in)
- search suggestions as you type
- stream sorting, including by what you watch
- tag filter: hold a card to hide its tags

**Keyboard and interface**

- own keyboard with Ukrainian and English layouts, an emote panel, favorite emote sets and vibration (the system keyboard is optional)
- Ukrainian or English interface
- button hints, a Controls page, a short tutorial
- sign-in with a code or a QR code
- updates from inside the app

### Requirements

- Nintendo Switch with custom firmware and the Homebrew Menu
- a Twitch account

### Install

1. Download the zip archive of the latest version from [Releases](https://github.com/vanchyk-i/TWNS/releases).
2. Unpack it to the root of the SD card. The app ends up in `/switch/TWNS/`.
3. Start TWNS with full memory: through a forwarder, or from the Homebrew Menu opened by holding R while starting any game.
4. Choose a language and sign in: open twitch.tv/activate and type the code from the screen, or scan the QR code.

Starting from the Album (applet mode) is not recommended: the app gets much less memory and fewer network connections and may be unstable.

Settings and the sign-in are stored in `/config/TWNS` on the card.

### Update

TWNS checks for a new version at startup and offers to install it. To check yourself, open Options, About. You can also replace `TWNS.nro` on the card; your settings stay.

### Authors

[vanchyk-i](https://github.com/vanchyk-i): idea, decisions, testing on the console. Claude (Anthropic): code.

### Licences and credits

TWNS is distributed under [GPL-3.0](LICENSE). You may use, change and share it freely. Anyone who shares it or a changed version must publish the source under the same licence. There is no warranty.

| Component | Licence |
|---|---|
| [borealis](https://github.com/xfangfang/borealis), UI library (changed, the changes are marked «TWNS») | Apache-2.0 |
| [twiNX](https://github.com/DomazinUS/twiNX) by HiroshiYamauchi: FFmpeg and mpv patches for Switch hardware decoding, some borealis fixes | GPL-3.0 |
| [mpv](https://mpv.io) 0.36, playback (patched, see `scripts/switch/mpv`) | GPL-2.0 or later |
| [FFmpeg](https://ffmpeg.org) 7.1, built with `--enable-gpl` (patched, see `scripts/switch/ffmpeg-libnx`) | GPL-2.0 or later |
| [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library), Project Nayuki | MIT |
| [Twemoji](https://github.com/jdecked/twemoji), emoji graphics | CC-BY 4.0 |
| Noto Sans and Noto Emoji fonts | SIL OFL 1.1 |
| DejaVu Sans font | DejaVu / Bitstream Vera licence |
| Material Icons | Apache-2.0 |

### Disclaimer

TWNS is not affiliated with or endorsed by Twitch or Nintendo. Twitch is a trademark of Twitch Interactive, Inc. Some features use Twitch's internal API, so they can stop working without notice.

### Known issues

- TWNS does not verify the certificates of the servers it connects to. On someone else's network, a person could intercept the connection and get access to your Twitch sign-in or replace an update. Use the app only on networks you trust: at home or through your own phone's hotspot, not on public Wi-Fi.
- The console's network services occasionally fail, and the video or chat stops. If leaving the player and opening the stream again does not help, restart the console.

We are working on both. Report other problems in [Issues](https://github.com/vanchyk-i/TWNS/issues).
