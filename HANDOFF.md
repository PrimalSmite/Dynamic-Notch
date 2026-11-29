# Handoff Context: Dynamic Notch (Quickshell / Hyprland)

> Сжатый контекст проекта, всех последних чатов, выполненных задач, текущего WIP и отложенного бэклога для быстрой передачи другому агенту.
> Актуально на: `2026-11-30` (`main`, `HEAD = 7235d3c`).

---

## 1. Суть проекта и стек

- **Что это:** Dynamic Island / Control Center для **Wayland (Hyprland)** на **Quickshell (QML + JS)** + POSIX-скрипты (`scripts/`).
- **Целевая машина:** Стационарный ПК на Arch/CachyOS + Hyprland. **Ноутбучные фичи (батарея, Wi-Fi, Bluetooth) сознательно вне скоупа.**
- **Экспериментальный `native/` (C++20 / GLES3):** PoC от 14 ноября (в `.gitignore`, ~95% на моках, без Live Activity). **Не трогать**, пока QML-версия не стабилизирована.
- **Базовая документация:** `AGENTS.md` (карта репозитория, IPC, конвенции), `docs/PANELS.md` (контракт панелей).

---

## 2. Архитектура и критические инварианты

- **Стейт-машина (`Island.qml`):** `win.mode` = `"panel"` | `"dashboard"` | `"osd"` | `"compact"`. В играх/fullscreen нотч скрывается (`win.notchHidden`), если включён `IslandPrefs.hideInGames`.
- **Геометрия `PanelWindow`:** `implicitHeight` обязан оставаться статичным (`modelData.height`), никогда не привязывать к анимированной высоте нотча. Click-through через `mask: Region`.
- **Focus Grab:** `HyprlandFocusGrab` активируется с debounce 180 мс (`grabArmTimer`). При открытии tray-меню (`win.trayMenuOpen`) фокус сбрасывается на `WlrKeyboardFocus.OnDemand`.
- **Контракт панелей (`panels/<Key>Panel.qml`):** ленивая загрузка через `Loader`, экспортируют `host` и `wantsKeyboard`, `implicitHeight <= Theme.px(460)`. Все размеры через `Theme.px(N)`, анимации через `Spring {}`.
- **Zero-Idle-CPU:** тяжёлые сервисы (`Spectrum.qml` / `cava`, поллинг прогресса в `Media.qml`) работают по счётчику `activeConsumers` и дают 0% CPU в простое.
- **Проверка:** запускать строго с таймаутом `timeout 15s qs -p .` (или `./scripts/run.sh`), проверять через `qs ipc --pid "$PID" call island <cmd>`.

---

## 3. Что уже выполнено (последние коммиты)

1. **Живой остров, физика и OSD (`e91ac36` → `218f5ae` → `156ac89`):**
   - Динамический акцент из обложки трека (`Media.trackAccent`), overshoot-физика громкости, тактильные Live Wings, «жидкие» воркспейсы, интерактивные OSD (трек/уведомления/буфер обмена).
   - Механический барабан раскладки (`EN ↔ RU`), живая медиа-капсула в Dashboard (`AudioWave` + акцентная рамка), направленные slide/scale-переходы между панелями (`Tab` / `Shift+Tab`).
   - Переключатель `liveClipboardPreview` (по умолчанию классический компактный OSD «Copied»).
   - ILA переключения трека в fullscreen (`66736ed`).
   - Исправлен баг мута виртуального микрофона AudioRelay (`Audio/Duplex` + `PwObjectTracker` на все ноды PipeWire) и поломка `MixerPanel` (`a629ab2`).
2. **Упаковка и шрифты (`8131141`, `03e714f`):**
   - Экспериментальный AUR `PKGBUILD`, шрифты по умолчанию переведены на Apple SF Pro/Mono, встроен `MaterialSymbolsRounded`.
3. **Новые ILA (`fa5ea73`, `7235d3c`):**
   - Тестовый ILA подключения/отключения геймпада (включая 2.4GHz донглы).
   - Редизайн ILA обратного отсчёта записи экрана (белый, без пустого центра) + новый ILA «сохранение записи».
   - **Убрано:** мигание иконки 3-го воркспейса (urgent/Steam) — признано нестабильным и отключено.
4. **Отдельное приложение настроек (`7235d3c`, WIP):**
   - `SettingsWindow.qml` (`FloatingWindow`, ленивая загрузка в `shell.qml`) + сервис `services/HyprConf.qml` (чтение/применение настроек Hyprland через `hyprctl`, сохранение в `~/.config/dynamic-notch/hyprland-settings.json`, синхронизация `variables.lua` и `hyprland-gui.lua`).
   - 10 категорий, поиск, IPC-команды `settingsApp` / `openSettingsCategory <cat>`, запуск из `SettingsPanel` и `LauncherPanel`.

---

## 4. Текущий незакоммиченный WIP в рабочей директории (`git diff`)

В дереве **14 изменённых файлов** (`+512 / -286`), не закоммичены — **не сбрасывать без спроса**:

- `components/MediaCard.qml` (крупный рефакторинг карточки медиа) и `panels/MediaPanel.qml`.
- `SettingsWindow.qml`, `panels/SettingsPanel.qml`, `services/HyprConf.qml`, `services/SysToggles.qml`, `services/IslandPrefs.qml`:
  - Доработка яркости (`ddcutil` по шинам i2c + `brightnessctl` с проверкой `/sys/class/backlight`), ленивая загрузка шрифтов и превью обоев в `SettingsWindow`, акцентные цвета (`Theme.controlFill` / `Theme.textOnAccent`), тумблер `liveRecorder`.
  - Режим **Duo** (`DuoBubble`) временно помечен в UI как `"(Duo — еще не работает)"` и отключён.
- Мелкие правки в `components/LiveWing.qml`, `components/DuoBubble.qml`, `components/LiveSlotContent.qml`, `services/LiveActivity.qml`, `panels/LauncherPanel.qml`, `scripts/run.sh`, `shell.qml`.

---

## 5. Отложенные задачи, известные баги и бэклог (по приоритетам)

### P0 — Критические баги и безопасность
- **Безопасность:**
  - Shell-инъекция в `services/Recorder.qml` (`sh -c` конкатенация) → перевести на массив аргументов `Process.command`.
  - Пароль `sudo` светится в `argv` в `services/Auth.qml` → передавать через `stdin`; валидировать путь `replyFile` (только FIFO в `$XDG_RUNTIME_DIR/dynamic-notch-askpass/`), убрать `rm -f` из QML.
  - Перенести `/tmp/di-*.pid` и FIFO в `$XDG_RUNTIME_DIR`; починить зависание `sudo -A` при ошибке `qs ipc` в `scripts/sudo-askpass.sh`.
- **Потеря данных и баги UI:**
  - `panels/NotesPanel.qml`: `saveDebounce` (400 мс) не сбрасывается при смене заметки/закрытии панели → перезапись новой заметки текстом старой; при пустой папке ввод теряется.
  - `Island.qml`: невидимые `MouseArea` (`width: 0; clip: true` без `visible`) перехватывают клики; залипание `trayMenuOpen`; переключение с `auth` на другую панель не вызывает `Auth.cancel()`; гонки `isGameActive`.
  - `panels/WallpaperPanel.qml`: `searchInput` забирает фокус и блокирует хоткеи (`R`, `O`, `F`, стрелки, `Space`); `encodeURI` не экранирует `#`/`?`.
  - `scripts/cliphist-thumbs.sh`: `comm -23` ломается на переходе `9 → 10`; `panels/ClipboardPanel.qml` не сбрасывает `Clipboard.surfaceOpen` в `onDestruction`.
  - `services/Calculator.qml`: запятая ломает `min(1,2)`/`log(2,8)`, `sin -30°` → `NaN`.
  - `components/Workspaces.qml`: захардкожен `hl.dsp.focus` без фолбэка на стандартный `workspace <id>`.

### P1 — Производительность и память ✅ Выполнено
- ~~Убрать 20 Гц блокирующий polling в `services/Keyboard.qml` и `blockLoading: true` в `services/SysInfo.qml`~~ (переведено на async `FileView`).
- ~~Ленивый `Loader` по `kind` в `components/LiveSlotContent.qml` и пауза `RollingClock` при `!visible`~~ (сделано).
- ~~Защита от бесконечного рестарта `wl-paste` в `services/Clipboard.qml` и сброс `levels` в `services/Spectrum.qml`~~ (сделано).
- ~~Остановить холостой 90 мс таймер в `panels/RecorderPanel.qml`~~ (тикает только при `Recorder.recording`).
- ~~Вынести полноэкранный backdrop из постоянного `PanelWindow` в `LazyLoader` + ограничить статическую `implicitHeight` в `Island.qml` до `Theme.px(660)`~~ (сделано).
- ~~Общий singleton `services/Clock.qml`, кэш превью в `panels/WallpaperPanel.qml`, пропуск обновлений `win.notif`/track-impulse на неактивных мониторах~~ (сделано).

### P2 — Недоделанные фичи и UX
- **Довести до конца `SettingsWindow.qml`** (сейчас WIP) и допилить/решить судьбу **Duo-режима** (`DuoBubble`).
- **Довести фичи, уже описанные в `README.md` / сервисах:**
  - `TimerPanel`: переключатель `Timer / Stopwatch` + список кругов (`Laps`).
  - `LauncherPanel`: UI для `Apps.togglePin()`, empty state.
  - `NotificationsPanel`: рендер `actions`-кнопок, клавиатурная навигация, подтверждение `Clear All`.
  - `WallpaperPanel`: UI-чипы фильтра папок (`All` + папки), горизонтальный скролл колесом.
  - `MixerPanel`: разделение скролла списка и громкости, выбор default input source.
  - `WeatherPanel`: состояния загрузки/ошибки, кнопка Refresh.
- **Глобальный UX:** `Alt+Left` во всех панелях, не перехватывать `Tab` в текстовых полях, унификация языка (сейчас смесь RU/EN) и раскладки JCUKEN, реальное применение `IslandPrefs.fontSize` (`Theme.fs`).

### P3 — Архитектура и переносимость
- Декомпозиция монолита `Island.qml` (`OsdOverlay`, `DashboardTopRow`, `DockBar`, `SystemTrayRow`, `PanelHost`, `HyprState`).
- Атомарная запись JSON, полная поддержка `XDG_*`, удаление личного хардкода (`Izhevsk`, `~/Изображения`, `cachyos-wallpapers`, `hl.dsp.focus`) и graceful degradation при отсутствии `cava`/`cliphist`/`gpu-screen-recorder`/`hyprsunset`.
- Синхронизация `docs/PANELS.md` и `README.md`, чистка старых git-веток и сжатие `assets/demo.gif` (23 МБ).

---

## 6. С чего начать новому агенту

1. Проверить `git status` / `git diff` — решить с пользователем, доделывать и коммитить ли текущий WIP (`SettingsWindow.qml`, `MediaCard.qml`, яркость).
2. Уточнить приоритет следующего шага: **допиливание `SettingsWindow`**, **закрытие P0-багов/безопасности**, **доработка панелей (P2)** или **подготовка к публичному релизу/AUR (P3)**.
