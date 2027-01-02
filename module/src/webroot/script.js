// The work directory keeps its inherited name: it is the storage/protocol namespace shared with
// the daemon, the injector and the monitor (see UPSTREAM.md), not branding.
const PROP_PATH = "/data/system_de/kzd/module.prop";
const CONFIG_PATH = "/data/system_de/kzd/config.prop";
const CONFIG_DIR = "/data/system_de/kzd";
const PACKAGES_LIST_PATH = "/data/system/packages.list";
const WATCH_STATUS_PATH = `${CONFIG_DIR}/watcher.status`;
// Written by zygiskd at start: who unmounts module traces for apps (kernel with SUSFS, or KriZygisk).
const KH_STATUS_PATH = `${CONFIG_DIR}/kernel_hiding.status`;
// The module directory follows the module id (build.gradle.kts).
const MODULE_DIR = "/data/adb/modules/krizygisk";
// AutoSystemBoost, read only: its module.prop version and the presence of its own marker files.
const ASB_MODULE_DIR = "/data/adb/modules/AutoSystemBoost";
const MODULE_MARKER = "@@NZMOD@@ ";
const LANG_STORAGE_KEY = "krizygisk.lang";
const THEME_STORAGE_KEY = "krizygisk.theme";
const THEMES = ["dark", "light", "glass"];
// Read once as a fallback so a language picked before the fork (same WebUI) survives the switch.
const LEGACY_LANG_STORAGE_KEY = "nyazygisk.lang";
// Languages kept in files of their own: locales/<code>.js, written by module/test/webui/locales.js
// from module/i18n/<code>.json. Russian and English are in this script.
const LOCALE_FILES = ["uk", "de", "es", "fr", "it", "pt", "tr", "id", "vi", "ja", "ko", "zh-Hans", "zh-Hant"];
const GOOD_STATUSES = new Set(["running", "injected", "tracing", "detached"]);
const BAD_STATUSES = new Set(["stopped", "exited", "crashed", "not_injected"]);
// config.prop switches shown as toggles: name (the label's i18n key; the input id is the name
// with "-" for "_"), config key when it is not the name, whether a missing key means on, and
// for the slim rows the placeholder they replace (t1 Settings, t2 Apps, t3 Apps experimental
// group): their markup is built
// here instead of a copy per row in index.html (page order within each placeholder).
// zygisk_only (K21): no Zygisk Next module in any process from the next Zygote start; it sits on
// the Apps page because the Settings page has to fit one screen.
// zn_services (upstream b0e1477, off by default): ZN modules may also load into the native
// services their zn_modules.txt names; the monitor picks the change up at the next exec.
// init_agent (upstream, off by default): the resident init bridge instead of tracing init, from
// the next monitor start (boot).
// spoof_props (upstream spoof.prop, off by default): spoof-props.sh applies spoof.prop once per boot.
// exclude_unmount (on): an excluded app's mounts are reverted as well. From v4.7 an excluded app
// never loads a module, whatever denylist_mode says.
const TOGGLES = [
  ["anonymous_memory", 0, 0, 1],
  ["custom_linker", 0, 0, 1],
  ["detach_init", "detach_init_after_boot", 0, 1],
  ["crash_protection", 0, 1, 1],
  ["exclude_unmount", 0, 1],
  ["zygisk_only", 0, 0, 2],
  ["zn_services", 0, 0, 3],
  ["init_agent", 0, 0, 3],
  ["spoof_props", 0, 0, 3],
  ["canary", 0, 0, 2],
  ["dmesg_log"],
];
const toggleId = (name) => name.replace(/_/g, "-");
// Switched-on rows go first in each group, page order otherwise (owner, 22.12.2026). Done when
// config.prop is read (page open, reload button), never on a tap, so no row moves under the finger.
function sortToggleRows() {
  const on = (r) => r.querySelector("input").checked;
  [1, 2, 3].forEach((slot) => {
    const rows = TOGGLES.filter((x) => x[3] === slot || (slot === 2 && x[0] === "exclude_unmount"))
      .map((x) => $(toggleId(x[0])).closest("label")).sort((a, b) => on(b) - on(a));
    const p = rows[0].parentNode, f = [...p.children].find((e) => rows.includes(e)).previousSibling;
    f ? f.after(...rows) : p.prepend(...rows);
  });
}
const PACKAGE_RE = /^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)+$/;

const I18N = {
  ru: {
    language: "Язык",
    brand_sub: "Зодчий зиготы",
    lang_failed: "Не удалось загрузить этот язык",
    tabs: "Разделы",
    tab_overview: "Обзор",
    tab_apps: "Приложения",
    tab_device: "Устройство",
    modules: "Активные модули",
    settings: "Настройки",
    monitor: "Монитор",
    zygote: "Zygote",
    daemon: "Демон",
    root: "Root",
    asb_module: "Модуль ASB",
    asb_absent: "Не установлен",
    asb_enabled: "Включён",
    asb_disabled: "Выключен",
    asb_remove: "Будет удалён после перезагрузки",
    asb_zy_present: "Zygisk: есть",
    asb_zy_parked: "Zygisk: отложен",
    asb_zy_absent: "Zygisk: нет",
    asb_hint_absent: "Модуль оптимизации",
    kernel: "Ядро",
    crash_protection: "Защита от падений",
    denylist_mode: "Приложения из DenyList",
    denylist_mode_0: "Не трогать",
    denylist_mode_1: "Без модулей",
    denylist_mode_2: "С модулями",
    denylist_hint_0: "KriZygisk не размонтирует их и загружает модули",
    denylist_hint_1: "Размонтировать и не загружать модули",
    denylist_hint_2: "Размонтировать и загружать модули",
    kernel_hiding: "Скрытие ядром",
    kernel_hiding_auto: "Авто",
    kernel_hiding_off: "Выкл",
    kernel_hiding_hint_auto: "Ядро на KernelSU+SUSFS, иначе — сам KriZygisk",
    kernel_hiding_hint_off: "Размонтирует всегда сам KriZygisk",
    kh_saved_reboot: "Применится после перезагрузки",
    dmesg_log: "Логи в dmesg",
    dmesg_log_hint: "Ключевые события — в журнал ядра",
    anonymous_memory_hint: "Если интерфейс системы не запускается — выключите первым",
    custom_linker_hint: "Встроенный загрузчик ELF, при сбое — системный",
    detach_init_hint: "После загрузки init отпускается",
    crash_protection_hint: "Модуль, уронивший Zygote, выключается до перезагрузки",
    zygisk_only_hint: "Модули Zygisk Next не загружаются",
    zn_services_hint: "Также в сервисах, экспериментально",
    init_agent_hint: "Вместо трассировки init, после перезагрузки",
    spoof_props_hint: "Свойства из spoof.prop, после перезагрузки",
    exp_title: "Экспериментальное",
    exp_hint: "ZN в сервисах, мост в init, spoof.prop",
    canary_hint: "Новый модуль сначала работает без system_server",
    set_engine: "Движок",
    set_protect: "Защита",
    set_protect_fmt: "{n} из 4 вкл.",
    ms_loaded: "Загружен",
    ms_dlopen_failed: "Не загрузился",
    ms_no_entry: "Нет точки входа",
    ms_rejected: "Отклонён",
    ms_rejected_api: "Отклонён: версия API",
    ms_rejected_unregistered: "Отклонён: не зарегистрирован",
    ms_rejected_incomplete: "Отклонён: неполный",
    ms_suspended: "Отключён до перезагрузки",
    ms_dormant: "Спит по просьбе модуля",
    suspended_banner: "{names}: уронил Zygote или system_server, отключён до перезагрузки",
    rejected_banner: "{names}: не зарегистрировался в Zygisk API. Вероятно, он для другого Zygisk или версии API: обновите его или спросите автора",
    report_button: "Отчёт в «Загрузки»",
    report_short: "Отчёт",
    copy_short: "Копировать",
    selftest_short: "Проверка 10\u00a0с",
    report_saved: "Отчёт сохранён в «Загрузки»",
    report_failed: "Не удалось собрать отчёт",
    report_slow: "Отчёт собирается — проверьте «Загрузки» через минуту",
    copy_info: "Скопировать сведения",
    copied: "Скопировано",
    copy_failed: "Не удалось скопировать",
    abi32: "32-bit приложения без модулей",
    hiding: "Скрытие",
    hiding_kernel: "Ядро",
    hiding_sub_kernel: "KriZygisk не дублирует",
    hiding_sub_own: "Размонтирует сам",
    mem: "Память KriZygisk: {m} МБ",
    mem_parts: "монитор {a} · демон {b}",
    mem_comp: "компаньоны {c}",
    sdk: "SDK",
    running: "Работает",
    tracing: "Отслеживается",
    exec_gate: "Шлюз exec",
    gate_no_node: "ядро со шлюзом, нет узла",
    detached: "Отпущен после загрузки",
    stopped: "Остановлен",
    exited: "Завершён",
    injected: "Внедрён",
    not_injected: "Не внедрён",
    crashed: "Сбой",
    unknown: "Неизвестно",
    status_ok: "Всё работает",
    status_ok_hint: "Все компоненты внедрены и работают",
    status_warn: "Работает частично",
    status_warn_hint: "Часть компонентов не работает",
    status_down: "Не работает",
    status_down_hint: "Zygisk выключен. Перезагрузите",
    status_unknown: "Состояние неизвестно",
    status_unknown_hint: "Не удалось прочитать текущее состояние",
    reload: "Обновить",
    theme: "Тема",
    theme_dark: "Тёмная",
    theme_light: "Светлая",
    theme_glass: "Liquid Glass",
    modules_none: "Нет активных модулей Zygisk",
    reloaded: "Обновлено",
    safe_title: "Безопасный режим",
    safe_hint: "Zygisk выключен: {n} загрузки подряд не завершились. Отчёт сохранит их следы.",
    safe_retry: "Попробовать снова",
    rival_title: "Включён другой Zygisk",
    rival_hint: "KriZygisk не запущен: {p}. Удалите лишний в менеджере рута и перезагрузитесь.",
    apply_hint: "Обновление установлено, KriZygisk и модули работают как прежде. Новая версия включится после быстрого перезапуска Android (≈20 с). Полная перезагрузка не нужна.",
    apply_hint_reboot: "Обновление установлено, KriZygisk и модули работают как прежде. Новая версия включится при следующей перезагрузке, когда вам удобно.",
    apply_now: "Применить",
    apply_confirm: "Нажмите ещё раз",
    apply_started: "Перезапуск Android…",
    safe_cleared: "KriZygisk запустится после перезагрузки",
    saved: "Сохранено",
    load_failed: "Не удалось прочитать состояние модуля",
    save_failed: "Не удалось сохранить настройку",
    bridge_missing: "Не найден поддерживаемый мост WebUI",
    anonymous_memory: "Анонимная память",
    custom_linker: "Собственный компоновщик",
    zygisk_only: "Только Zygisk (без ZN)",
    zn_services: "ZN в сервисах",
    init_agent: "Мост в init",
    spoof_props: "Свойства spoof.prop",
    detach_init: "Снимать трассировку после загрузки",
    plt_engine: "Движок PLT-хуков",
    app_exclude: "Исключение приложений",
    app_exclude_hint: "В отмеченных модули не загружаются.",
    exclude_unmount: "Размонтировать у исключённых",
    exclude_unmount_hint: "Также скрыть монтирования",
    search_apps: "Поиск по названию или пакету",
    user_apps: "Пользовательские приложения",
    filter_all: "Все",
    filter_excluded: "Исключённые",
    apps_loading: "Загрузка приложений…",
    apps_failed: "Не удалось получить список приложений",
    apps_none: "Нет пользовательских приложений",
    apps_no_match: "Нет подходящих приложений",
    pending_restart: "Перезапустите приложение",
    shared_uid: "Общий UID ещё с {n} пакетами; переключаются вместе",
    shared_uid_system: "Общий UID с системным пакетом, исключить нельзя",
    companion: "Компаньон",
    watch_title: "Наблюдение за config.prop",
    watch_mode: "Режим",
    watch_last: "Последнее перечитывание",
    watch_reloads: "Перечитываний",
    watch_events: "События",
    launch: "Запуски приложений",
    launch_v: "медиана {m} мкс · {s} из {n} без запроса к демону",
    wc_total: "всего",
    wc_applied: "применено",
    wc_unchanged: "без изм.",
    wc_errors: "ошибок",
    wc_merged: "объединено",
    wc_overflows: "переполн.",
    wc_rewatches: "перерег.",
    watch_hint: "Обновляется при открытии страницы и по кнопке «Обновить».",
    wm_inotify: "События (inotify)",
    wm_degraded: "Без наблюдателя: чтение по запросу",
    wm_error: "Наблюдатель остановлен: чтение по запросу",
    wm_starting: "Запускается",
    wm_stopped: "Остановлен",
    wm_missing: "Статуса пока нет",
    ws_active: "Активно",
    ws_ancestor: "Ожидание появления каталога",
    ws_lost: "Не отслеживается",
    wr_initial: "Первая загрузка",
    wr_applied: "Применено",
    wr_unchanged: "Без изменений",
    wr_error: "Отклонено: действует прежний список",
    wr_none: "Ещё не было",
    we_io: "ошибка чтения",
    we_permission: "нет доступа",
    we_too_large: "файл слишком большой",
    we_not_utf8: "не UTF-8",
    we_nul: "нулевой байт в файле",
    we_malformed: "повреждённая строка",
    we_bad_package: "недопустимое имя пакета",
    we_bad_value: "недопустимое значение",
    we_packages_list: "packages.list не читается",
    we_inotify_init: "inotify недоступен",
    we_watch_add: "не удалось поставить наблюдение",
    we_poll: "сбой ожидания событий",
    we_read: "сбой чтения событий",
    ms_skipped: "Пропущен по выбору приложений",
    mod_off: "Выключен (с запуска приложения)",
    scope_badge: "По приложениям",
    canary_badge: "Пробный запуск",
    integrity_badge: "Файл модуля изменён без обновления",
    allow: "Разрешить",
    cost: "+{n} мс",
    mod_mem: "~{n} КБ",
    scope_all: "Все приложения",
    scope_only: "Только выбранные",
    scope_except: "Все, кроме выбранных",
    save: "Сохранить",
    cancel: "Отменить",
    canary: "Пробный запуск модулей",
    bis_btn: "Найти сбойный модуль",
    bis_hint: "Выключает модули по очереди и находит виновника",
    bis_pick: "Какое приложение падает?",
    bis_ask: "Запустите приложение. Упало? (осталось проверить: {n})",
    yes: "Да",
    no: "Нет",
    bis_found: "Виновник: {m}",
    bis_none: "Падает и без модулей: дело не в них.",
    bis_exclude: "Исключить модуль для этого приложения",
    selftest: "Проверка за 10 секунд",
    st_ok: "Всё в порядке",
    st_warn: "Есть предупреждения",
    st_fail: "Есть ошибка",
  },
  en: {
    language: "Language",
    brand_sub: "Zygote Architect",
    lang_failed: "Could not load this language",
    tabs: "Tabs",
    tab_overview: "Overview",
    tab_apps: "Apps",
    tab_device: "Device",
    modules: "Active modules",
    settings: "Settings",
    monitor: "Monitor",
    zygote: "Zygote",
    daemon: "Daemon",
    root: "Root",
    asb_module: "ASB module",
    asb_absent: "Not installed",
    asb_enabled: "Enabled",
    asb_disabled: "Disabled",
    asb_remove: "Will be removed after reboot",
    asb_zy_present: "Zygisk: yes",
    asb_zy_parked: "Zygisk: parked",
    asb_zy_absent: "Zygisk: no",
    asb_hint_absent: "Tuning module",
    kernel: "Kernel",
    crash_protection: "Crash protection",
    denylist_mode: "DenyList apps",
    denylist_mode_0: "Ignore",
    denylist_mode_1: "No modules",
    denylist_mode_2: "With modules",
    denylist_hint_0: "KriZygisk does not unmount them and loads modules",
    denylist_hint_1: "Unmount and load no modules",
    denylist_hint_2: "Unmount and load modules",
    kernel_hiding: "Kernel hiding",
    kernel_hiding_auto: "Auto",
    kernel_hiding_off: "Off",
    kernel_hiding_hint_auto: "Kernel on KernelSU+SUSFS, otherwise KriZygisk itself",
    kernel_hiding_hint_off: "KriZygisk always unmounts by itself",
    kh_saved_reboot: "Saved — applies after reboot",
    dmesg_log: "Log to dmesg",
    dmesg_log_hint: "Key events are kept in the kernel log",
    anonymous_memory_hint: "If the system UI does not start, turn this off first",
    custom_linker_hint: "Built-in ELF loader; the system one if it fails",
    detach_init_hint: "init is released after boot: less load",
    crash_protection_hint: "A module that crashed Zygote is off until reboot",
    zygisk_only_hint: "Zygisk Next modules are not loaded",
    zn_services_hint: "Also in services, experimental",
    init_agent_hint: "Replaces init tracing, after reboot",
    spoof_props_hint: "Properties from spoof.prop, after reboot",
    exp_title: "Experimental",
    exp_hint: "ZN in services, init bridge, spoof.prop",
    canary_hint: "A new module first runs without system_server",
    set_engine: "Engine",
    set_protect: "Protection",
    set_protect_fmt: "{n} of 4 on",
    ms_loaded: "Loaded",
    ms_dlopen_failed: "Failed to load",
    ms_no_entry: "No entry point",
    ms_rejected: "Rejected",
    ms_rejected_api: "Rejected: API version",
    ms_rejected_unregistered: "Rejected: not registered",
    ms_rejected_incomplete: "Rejected: incomplete",
    ms_suspended: "Off until reboot",
    ms_dormant: "Sleeping at its own request",
    suspended_banner: "{names}: crashed Zygote or system_server, off until reboot",
    rejected_banner: "{names}: did not register with the Zygisk API. Probably made for another Zygisk or API version: update it or ask its author",
    report_button: "Save report to Downloads",
    report_short: "Report",
    copy_short: "Copy",
    selftest_short: "Check 10\u00a0s",
    report_saved: "Report saved to Downloads",
    report_failed: "Could not create the report",
    report_slow: "The report is still being built — check Download in a minute",
    copy_info: "Copy information",
    copied: "Copied",
    copy_failed: "Could not copy",
    abi32: "32-bit apps without modules",
    hiding: "Hiding",
    hiding_kernel: "Kernel",
    hiding_sub_kernel: "KriZygisk does not repeat it",
    hiding_sub_own: "Unmounts by itself",
    mem: "KriZygisk memory: {m} MB",
    mem_parts: "monitor {a} · daemon {b}",
    mem_comp: "companions {c}",
    sdk: "SDK",
    running: "Running",
    tracing: "Tracing",
    exec_gate: "Exec gate",
    gate_no_node: "kernel has the gate, no node",
    detached: "Init released",
    stopped: "Stopped",
    exited: "Exited",
    injected: "Injected",
    not_injected: "Not injected",
    crashed: "Crashed",
    unknown: "Unknown",
    status_ok: "All systems working",
    status_ok_hint: "Every component is injected and running",
    status_warn: "Partially working",
    status_warn_hint: "Some components are not running; modules may not load",
    status_down: "Not working",
    status_down_hint: "Zygisk is not active. Reboot the device",
    status_unknown: "Status unknown",
    status_unknown_hint: "The current status could not be read",
    reload: "Reload",
    theme: "Theme",
    theme_dark: "Dark",
    theme_light: "Light",
    theme_glass: "Liquid Glass",
    modules_none: "No active Zygisk modules",
    reloaded: "Reloaded",
    safe_title: "Safe mode",
    safe_hint: "Zygisk is off: {n} boots in a row did not complete. A report keeps their evidence.",
    safe_retry: "Try again",
    rival_title: "Another Zygisk is on",
    rival_hint: "KriZygisk did not start: {p}. Remove one in your root manager, then reboot.",
    apply_hint: "Update installed; KriZygisk and your modules keep working. The new version starts after a quick Android restart (~20 s). No full reboot needed.",
    apply_hint_reboot: "Update installed; KriZygisk and your modules keep working. The new version starts at the next reboot, whenever it suits you.",
    apply_now: "Apply",
    apply_confirm: "Tap again to confirm",
    apply_started: "Restarting Android…",
    safe_cleared: "KriZygisk starts after a reboot",
    saved: "Saved",
    load_failed: "Failed to read module status",
    save_failed: "Failed to save setting",
    bridge_missing: "No supported WebUI bridge detected",
    anonymous_memory: "Anonymous memory",
    custom_linker: "Custom linker",
    zygisk_only: "Zygisk only (no ZN modules)",
    zn_services: "ZN in native services",
    init_agent: "Init bridge",
    spoof_props: "spoof.prop properties",
    detach_init: "Release init after boot",
    plt_engine: "PLT hook engine",
    app_exclude: "App exclusion",
    app_exclude_hint: "Checked apps load no modules.",
    exclude_unmount: "Unmount for excluded apps",
    exclude_unmount_hint: "Also hide mounts",
    search_apps: "Search name or package",
    user_apps: "User apps",
    filter_all: "All",
    filter_excluded: "Excluded",
    apps_loading: "Loading apps…",
    apps_failed: "Failed to list apps",
    apps_none: "No user apps",
    apps_no_match: "No matching apps",
    pending_restart: "Restart app",
    shared_uid: "Shares a UID with {n} other package(s); they switch together",
    shared_uid_system: "Shares a UID with a system package and cannot be excluded",
    companion: "Companion",
    watch_title: "config.prop watcher",
    watch_mode: "Mode",
    watch_last: "Last reload",
    watch_reloads: "Reloads",
    watch_events: "Events",
    launch: "App starts",
    launch_v: "median {m} µs · {s} of {n} without a daemon request",
    wc_total: "total",
    wc_applied: "applied",
    wc_unchanged: "unchanged",
    wc_errors: "errors",
    wc_merged: "merged",
    wc_overflows: "overflows",
    wc_rewatches: "re-watches",
    watch_hint: "Updated when the page opens and when you tap Reload.",
    wm_inotify: "Events (inotify)",
    wm_degraded: "No watcher: read on every request",
    wm_error: "Watcher stopped: read on every request",
    wm_starting: "Starting",
    wm_stopped: "Stopped",
    wm_missing: "No status yet",
    ws_active: "Active",
    ws_ancestor: "Waiting for the directory to appear",
    ws_lost: "Not watched",
    wr_initial: "First load",
    wr_applied: "Applied",
    wr_unchanged: "No change",
    wr_error: "Refused: the last good list stays",
    wr_none: "Not yet",
    we_io: "read error",
    we_permission: "no access",
    we_too_large: "file too large",
    we_not_utf8: "not UTF-8",
    we_nul: "NUL byte in the file",
    we_malformed: "damaged line",
    we_bad_package: "invalid package name",
    we_bad_value: "invalid value",
    we_packages_list: "packages.list unreadable",
    we_inotify_init: "inotify unavailable",
    we_watch_add: "could not add the watch",
    we_poll: "event wait failed",
    we_read: "event read failed",
    ms_skipped: "Skipped by app scope",
    mod_off: "Off (applies at next app launch)",
    scope_badge: "Per app",
    canary_badge: "Trial run",
    integrity_badge: "Module file changed without an update",
    allow: "Allow",
    cost: "+{n} ms",
    mod_mem: "~{n} KB",
    scope_all: "All apps",
    scope_only: "Only selected",
    scope_except: "All except selected",
    save: "Save",
    cancel: "Cancel",
    canary: "Trial run for new modules",
    bis_btn: "Find the crashing module",
    bis_hint: "Switches modules off in turns to find the one that crashes an app",
    bis_pick: "Which app crashes?",
    bis_ask: "Launch the app. Did it crash? ({n} left to check)",
    yes: "Yes",
    no: "No",
    bis_found: "Culprit: {m}",
    bis_none: "The app crashes without modules too: not a module.",
    bis_exclude: "Exclude the module for this app",
    selftest: "10-second check",
    st_ok: "All good",
    st_warn: "Warnings",
    st_fail: "Error",
  },
};

let currentLang = pickInitialLanguage();
let currentTab = "overview";
let currentPltEngine = "yukiplt";
let toastTimer = null;
let refreshing = false;
// Last successful status snapshot, kept so a language switch re-renders without a shell round trip.
let snapshot = null;

// User apps as { pkg, label, appId }, plus every installed package grouped by app id.
let userApps = [];
let appIdGroups = new Map();
let userPackages = new Set();
let appsState = "loading";
// The app list (pm list packages and the manager's label lookup for every user app) is read only
// once a page needs it: the Apps tab, a module's scope sheet or the culprit search. Opening the
// WebUI on Overview costs one root shell call instead of two.
let appsWanted = false, appsLoad = null;
const needApps = () => (appsWanted = true, appsState === "ready" ? Promise.resolve() : appsLoad || (appsLoad = loadApps().finally(() => { appsLoad = null; })));
let appFilter = "all";

// excludedApps is what the UI shows; savedExcluded is what config.prop holds. initialExcluded
// is the list when the page opened, used to flag apps that need a restart.
let excludedApps = new Set();
let savedExcluded = new Set();
let initialExcluded = null;
// Live restart tracking (upstream ee71991): pendingSince maps an app id to the kernel starttime
// tick of the config.prop write that changed it while it ran; the badge goes once every process
// of the app started after that tick (restarted) or exited. The ticks come from /proc with each
// apps/exclusion write; without them (no /proc data) the badge falls back to "changed since the
// page opened". Kept per boot (btime) in localStorage so a reopened page still knows.
const PENDING_STORAGE_KEY = "krizygisk.pending_restart";
let procsKnown = false, bootId = "", procPollTimer = null, procsRefreshing = false;
let runningOldest = new Map(), runningNewest = new Map(), pendingSince = new Map(), baselineById = new Map();
let savedExcludeUnmount = true;
// Set once config.prop has been read: until then excludedApps is empty, not the saved list, so
// the app rows are not shown and a toggle cannot overwrite exclude_apps with it.
let configLoaded = false;

// Every config.prop write goes through this chain so concurrent toggles cannot clobber the
// shared temp file or each other's keys.
let configWrite = Promise.resolve();

const $ = (id) => document.getElementById(id);
// Every match of a selector, iterated with forEach.
const $$ = (sel) => document.querySelectorAll(sel);
// The small line under the Root and Kernel tiles, made on first use: keeps index.html in its 4 KiB block.
const tileSub = (id) => $(id + "-sub") || $(id).insertAdjacentElement("afterend", Object.assign(document.createElement("span"), { className: "tile-sub mono", id: id + "-sub" }));

// Theme: dark (AMOLED), light or Liquid Glass. index.html applies the stored choice before the
// first paint; this keeps the switch, the browser chrome colour and the stored value in step.
function currentTheme() {
  const t = document.documentElement.getAttribute("data-theme");
  return THEMES.includes(t) ? t : "dark";
}

function updateThemeButtons() {
  const theme = currentTheme();
  $$("#theme-toggle button[data-theme-choice]").forEach((button) => {
    const on = button.dataset.themeChoice === theme;
    button.setAttribute("aria-checked", String(on));
    button.tabIndex = on ? 0 : -1;
  });
  const meta = document.querySelector('meta[name="theme-color"]');
  if (meta) meta.setAttribute("content", theme === "light" ? "#F1F2F4" : "#000000");
}

function setTheme(theme) {
  if (!THEMES.includes(theme)) return;
  document.documentElement.setAttribute("data-theme", theme);
  try {
    localStorage.setItem(THEME_STORAGE_KEY, theme);
  } catch (_) {
    // Storage may be unavailable in some WebViews; the choice then lasts this session.
  }
  updateThemeButtons();
}

document.addEventListener("DOMContentLoaded", () => {
  [1, 2, 3].forEach((slot) => {
    $("t" + slot).outerHTML = TOGGLES.filter((x) => x[3] === slot).map(([name, , on]) =>
      `<label class="toggle-row slim" for="${toggleId(name)}"><span class="toggle-text"><span class="strong" data-i18n="${name}"></span>` +
      (I18N.ru[name + "_hint"] ? `<span class="hint" data-i18n="${name}_hint"></span>` : "") + "</span>" +
      `<input id="${toggleId(name)}" type="checkbox" role="switch"${on ? " checked" : ""}><span class="switch" aria-hidden="true"></span></label>`).join("");
  });
  updateThemeButtons();
  $("theme-toggle").addEventListener("click", (event) => {
    const button = event.target.closest("button[data-theme-choice]");
    if (button) setTheme(button.dataset.themeChoice);
  });
  $("theme-toggle").addEventListener("keydown", (event) => {
    const step = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[event.key];
    if (!step) return;
    event.preventDefault();
    const next = THEMES[(THEMES.indexOf(currentTheme()) + step + THEMES.length) % THEMES.length];
    setTheme(next);
    const target = document.querySelector(`#theme-toggle button[data-theme-choice="${next}"]`);
    if (target) target.focus();
  });

  // Language: a header button opens a small menu; a choice, Escape or a tap elsewhere closes it.
  const langMenu = $("lang-select");
  const setLangMenu = (open) => {
    langMenu.hidden = !open;
    $("btn-lang").setAttribute("aria-expanded", String(open));
    if (open) {
      const current = langMenu.querySelector(`button[data-lang="${currentLang}"]`);
      if (current) current.focus();
    }
  };
  $("btn-lang").addEventListener("click", (event) => {
    event.stopPropagation();
    setLangMenu(langMenu.hidden);
  });
  {
    const tg = $("tg-link");
    if (tg) tg.addEventListener("click", () => {
      exec("am start -a android.intent.action.VIEW -d 'tg://resolve?domain=KRILIKD' >/dev/null 2>&1 || am start -a android.intent.action.VIEW -d 'https://t.me/KRILIKD' >/dev/null 2>&1");
    });
  }
  document.addEventListener("click", (event) => {
    if (!langMenu.hidden && !event.target.closest(".lang-wrap")) setLangMenu(false);
  });
  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape" && !langMenu.hidden) {
      setLangMenu(false);
      $("btn-lang").focus();
    }
  });

  langMenu.addEventListener("click", async (event) => {
    const button = event.target.closest("button[data-lang]");
    if (!button) return;
    setLangMenu(false);
    const code = button.dataset.lang;
    const done = await switchLanguage(code);
    if (done === false) showToast("lang_failed", true);
    if (!done) return;
    try {
      localStorage.setItem(LANG_STORAGE_KEY, code);
    } catch (_) {
      // Storage may be unavailable in some WebViews; the choice then lasts this session.
    }
  });

  $("plt-engine-select").addEventListener("click", async (event) => {
    const button = event.target.closest("button[data-engine]");
    if (button && button.dataset.engine !== currentPltEngine) {
      const newEngine = button.dataset.engine;
      currentPltEngine = newEngine;
      updatePltEngineButtons();
      const result = await queueConfigWrite("plt_engine", () => newEngine);
      if (result && result.code === 0) {
        showToast("kh_saved_reboot");
      } else {
        showToast("save_failed", true);
      }
    }
  });

  document.querySelector(".tabbar").addEventListener("click", (event) => {
    const button = event.target.closest("button[data-tab]");
    if (button) {
      setTab(button.dataset.tab);
    }
  });

  // Swipe left/right to move between tabs (parity with ASB). Only decisive horizontal gestures
  // count, so vertical scrolling is untouched; drags that start on a segmented control, a text
  // field or while a dialog is open are left to that element.
  (function () {
    const ORDER = ["overview", "settings", "device", "apps"];
    let x0 = null, y0 = null, t0 = 0, tracking = false, swiped = false;
    document.addEventListener("touchstart", (e) => {
      // Clear the stray-tap latch per gesture: Chromium drops the trailing click once a touch
      // moves past the slop (a >=55px swipe always does), so a flag armed on the last swipe may
      // never have been consumed; without this reset it would swallow this new, deliberate tap.
      swiped = false;
      if (e.touches && e.touches.length > 1) { tracking = false; return; }
      if (document.querySelector("dialog[open]")) { tracking = false; x0 = null; return; }
      const tg = e.target;
      if (tg && tg.closest && tg.closest("input, select, textarea, [type=range], #denylist-mode-select, #kernel-hiding-select, #app-filter")) {
        tracking = false; x0 = null; return;
      }
      const t = e.touches[0]; x0 = t.clientX; y0 = t.clientY; t0 = Date.now(); tracking = true;
    }, { passive: true });
    document.addEventListener("touchend", (e) => {
      if (!tracking || x0 === null) return; tracking = false;
      const t = (e.changedTouches && e.changedTouches[0]) || e;
      const dx = t.clientX - x0, dy = t.clientY - y0, dt = Date.now() - t0; x0 = y0 = null;
      if (dt > 800 || Math.abs(dx) < 55 || Math.abs(dy) > Math.abs(dx) * 0.6) return;
      let i = ORDER.indexOf(currentTab); if (i < 0) i = 0;
      const ni = dx < 0 ? Math.min(ORDER.length - 1, i + 1) : Math.max(0, i - 1);
      // Arm on any tab-changing swipe (bar or content), so a trailing click never falls through
      // onto a control in the view just swapped in; touchstart re-arms per gesture.
      if (ni !== i) { swiped = true; setTab(ORDER[ni]); }
    }, { passive: true });
    // Swallow exactly one trailing click after a swipe, wherever it lands.
    document.addEventListener("click", (e) => {
      if (!swiped) return; swiped = false;
      e.stopPropagation(); e.preventDefault();
    }, true);
  })();

  $("btn-reload").addEventListener("click", () => {
    refresh(true);
  });
  document.addEventListener("visibilitychange", () => {
    syncProcPoll();
    if (!document.hidden && appsState === "ready") refreshRunningProcs();
  });
  TOGGLES.forEach(([name, key]) => {
    $(toggleId(name)).addEventListener("change", (event) => saveToggle(event.target, key || name).then(renderSetHero));
  });
  $("denylist-mode-select").addEventListener("click", async (event) => {
    const button = event.target.closest("button[data-mode]");
    if (button && button.dataset.mode !== currentDenylistMode) {
      const mode = button.dataset.mode;
      currentDenylistMode = mode;
      updateDenylistButtons();
      const result = await queueConfigWrite("denylist_mode", () => mode);
      showToast(result && result.code === 0 ? "saved" : "save_failed", !(result && result.code === 0));
    }
  });
  $("kernel-hiding-select").addEventListener("click", async (event) => {
    const button = event.target.closest("button[data-kh]");
    if (button && button.dataset.kh !== currentKernelHiding) {
      const kh = button.dataset.kh;
      currentKernelHiding = kh;
      updateKernelHidingButtons();
      const result = await queueConfigWrite("kernel_hiding", () => kh);
      // The daemon decides the unmount owner once at start, so the change lands on the next boot.
      showToast(result && result.code === 0 ? "kh_saved_reboot" : "save_failed", !(result && result.code === 0));
    }
  });
  $("btn-report").addEventListener("click", createReport);
  $("btn-copy").addEventListener("click", copyInfo);
  $("btn-selftest").addEventListener("click", selfTest);
  $("btn-bisect").addEventListener("click", openBisect);
  $("module-list").addEventListener("click", moduleClick);
  $("module-list").addEventListener("keydown", moduleClick);
  $("sheet").addEventListener("click", sheetClick);
  $("sheet").addEventListener("close", () => bisEnd("cancel"));
  $("btn-safe-retry").addEventListener("click", clearSafeMode);
  $("btn-apply").addEventListener("click", applyUpdate);
  $("app-search").addEventListener("input", () => {
    renderApps();
  });
  $("app-filter").addEventListener("click", (event) => {
    const button = event.target.closest("button[data-filter]");
    if (button) {
      appFilter = button.dataset.filter;
      renderApps();
    }
  });
  $("app-list").addEventListener("change", (event) => {
    const input = event.target;
    if (input && input.dataset && input.dataset.pkg) {
      toggleApp(input.dataset.pkg, input.checked);
    }
  });

  setTab(currentTab);
  if (I18N[currentLang]) {
    applyTranslations();
  } else {
    // A saved language that lives in a file: the page is filled in once it is read (a local
    // file, a few milliseconds). If that takes longer or fails, English meanwhile.
    const saved = currentLang;
    currentLang = "en";
    const late = setTimeout(applyTranslations, 150);
    switchLanguage(saved).then((done) => {
      clearTimeout(late);
      if (!done) applyTranslations();
    });
  }
  refresh(false);
});

// Russian and English are built in. Every other language of the menu is one file under
// locales/, read only when it is chosen or was chosen before: nothing is loaded, parsed or kept
// for a language nobody uses. A saved choice wins (the KriZygisk key, else the inherited one);
// otherwise Russian, the fork's default. A saved language this build does not have is skipped
// like any unknown value.
function pickInitialLanguage() {
  try {
    for (const key of [LANG_STORAGE_KEY, LEGACY_LANG_STORAGE_KEY]) {
      const stored = localStorage.getItem(key);
      if (stored && (Object.prototype.hasOwnProperty.call(I18N, stored) || LOCALE_FILES.includes(stored))) {
        return stored;
      }
    }
  } catch (_) {
    // Storage may be unavailable in some WebViews: the default applies.
  }
  return "ru";
}

// A locale file is one call: kzLocale("<code>", [the texts in the order of the English keys]).
// A file for another set of keys (another length) is not taken.
let langRequest = 0;
const localeLoads = {};
window.kzLocale = (code, texts) => {
  const keys = Object.keys(I18N.en);
  if (!LOCALE_FILES.includes(code) || !Array.isArray(texts) || texts.length !== keys.length) return;
  const dict = {};
  keys.forEach((key, index) => {
    if (typeof texts[index] === "string" && texts[index]) dict[key] = texts[index];
  });
  I18N[code] = dict;
};

function loadLocale(code) {
  if (Object.prototype.hasOwnProperty.call(I18N, code)) return Promise.resolve(true);
  if (!LOCALE_FILES.includes(code)) return Promise.resolve(false);
  if (!localeLoads[code]) {
    localeLoads[code] = new Promise((resolve) => {
      const script = document.createElement("script");
      script.src = `locales/${code}.js`;
      script.onload = () => resolve(Object.prototype.hasOwnProperty.call(I18N, code));
      script.onerror = () => resolve(false);
      document.head.appendChild(script);
    }).then((loaded) => {
      // A failed read may be tried again by the next tap.
      if (!loaded) localeLoads[code] = null;
      return loaded;
    });
  }
  return localeLoads[code];
}

// true: the page is in that language now; false: its file cannot be read, nothing changed;
// null: a later tap, on the language in use included, took over while the file was read.
async function switchLanguage(code) {
  const request = ++langRequest;
  const loaded = await loadLocale(code);
  if (request !== langRequest) return null;
  if (!loaded) return false;
  currentLang = code;
  applyTranslations();
  return true;
}

// The chosen language, then English, then Russian: a text missing from a file is shown in English.
function t(key, vars) {
  const local = I18N[currentLang] || I18N.en;
  let text = local[key];
  if (text === undefined) text = I18N.en[key];
  if (text === undefined) text = I18N.ru[key] !== undefined ? I18N.ru[key] : key;
  if (vars) {
    Object.keys(vars).forEach((name) => {
      text = text.replace(`{${name}}`, () => vars[name]);  // a function: "$&" in a value stays text
    });
  }
  return text;
}

// The brand name and the slogan fit the room beside the header controls, as in KRINTEGRITY /
// KriSUSFS: each sized on its own against the slot, the name capped at 17px so the three bars read
// at one scale, the slogan at ~0.56x of it and never wider than the slot.
function fitBrand() {
  const [name, slogan] = $$(".title,.subtitle"), room = $$(".header-actions")[0].getBoundingClientRect().left - name.getBoundingClientRect().left - 10;
  const fit = (el, max) => {
    const probe = document.body.appendChild(el.cloneNode(true));
    probe.style.cssText = "position:absolute;font-size:100px;width:auto;overflow:visible";
    const size = Math.min(max, Math.floor(room * 100 / probe.offsetWidth));
    probe.remove();
    el.style.fontSize = Math.max(7, size) + "px";
    return size;
  };
  if (room > 24) fit(slogan, Math.floor(fit(name, 17) * 0.56));
}
addEventListener("resize", fitBrand);

function applyTranslations() {
  document.documentElement.lang = currentLang;
  $$("[data-i18n]").forEach((element) => {
    element.textContent = t(element.getAttribute("data-i18n"));
  });
  $$("[data-i18n-placeholder]").forEach((element) => {
    element.placeholder = t(element.getAttribute("data-i18n-placeholder"));
  });
  $$("[data-i18n-aria]").forEach((element) => {
    element.setAttribute("aria-label", t(element.getAttribute("data-i18n-aria")));
  });
  $$("[data-i18n-title]").forEach((element) => {
    element.title = t(element.getAttribute("data-i18n-title"));
  });
  $$("#lang-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.lang === currentLang));
  });
  const chosen = Array.from($$("#lang-select button")).find((button) => button.dataset.lang === currentLang);
  $("v-lang-code").textContent = (chosen && chosen.dataset.short) || currentLang.toUpperCase();
  updatePltEngineButtons();
  updateDenylistButtons();
  updateKernelHidingButtons();
  fitBrand();

  renderOverview();
  renderApps();
}

let currentDenylistMode = "2";
function updateDenylistButtons() {
  $$("#denylist-mode-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.mode === currentDenylistMode));
  });
  $("denylist-mode-hint").textContent = t(`denylist_hint_${currentDenylistMode}`);
  renderSetHero();
}

// Who unmounts module traces: auto (kernel on KernelSU+SUSFS, else KriZygisk) or off (KriZygisk
// always). The daemon reads this once at start, so a change applies on the next boot; the actual
// owner in effect is shown on the Device page (renderHiding). "on" from a hand-edited config.prop
// shows as Auto here, since the daemon treats anything but off/0 as kernel-where-it-can.
let currentKernelHiding = "auto";
function updateKernelHidingButtons() {
  $$("#kernel-hiding-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.kh === currentKernelHiding));
  });
  $("kernel-hiding-hint").textContent = t(`kernel_hiding_hint_${currentKernelHiding}`);
  $("v-kh-current").textContent = t(`kernel_hiding_${currentKernelHiding}`);
}

// A tap on button `id` runs diagnostics.sh <command> once (the button is off until it returns)
// and hands the result to `done`.
async function diagTap(id, command, done) {
  const exec = getExec();
  const button = $(id);
  if (!exec || button.disabled) return;
  button.disabled = true;
  try {
    await done(await exec(`sh ${MODULE_DIR}/diagnostics.sh ${command}`));
  } finally {
    button.disabled = false;
  }
}

// The rite over the page while the report is built: under a pair of compasses the zygote divides
// into seven cells, they close into the Flower of Life, and the eye opens in the triangle; it stays
// shut when there is no report. It only shows what goes on: a tap closes it, the report goes on.
const RITE_MIN = 2300;
function openRite(key) {
  const turn = (n, r, shape) => Array.from({ length: n }, (_, i) => shape((i * 2 * Math.PI) / n - Math.PI / 2, r, i)).join("");
  const at = (angle, r) => `${(r * Math.cos(angle)).toFixed(1)} ${(r * Math.sin(angle)).toFixed(1)}`;
  const line = (n, from, to) => turn(n, 0, (g, _, i) => `<path d="M${at(g, from)}L${at(g, i % 2 ? to : to + (to - from) / 2)}"/>`);
  const cell = (g, r, i) => {
    const [x, y] = at(g, r).split(" ");
    return `<g class="rite-cell" style="--x:${x}px;--y:${y}px;--i:${i + 1}"><circle r="44"/><circle class="core" r="4"/></g>`;
  };
  const petals = turn(6, 88, (g, r) => `<circle cx="${at(g, r).replace(" ", '" cy="')}" r="44"/>`) +
    turn(6, 76.2, (g, r) => `<circle cx="${at(g + Math.PI / 6, r).replace(" ", '" cy="')}" r="44"/>`);
  const veil = document.createElement("div");
  veil.className = "rite";
  veil.id = "rite";
  veil.setAttribute("role", "status");
  veil.innerHTML = `<svg viewBox="-200 -200 400 400" aria-hidden="true">
<g class="rite-rays">${line(48, 142, 172)}</g>
<g class="rite-ring"><circle r="136"/><circle r="142"/>${line(12, 136, 128)}</g>
<g class="rite-ring back"><circle r="152" stroke-dasharray="2 13.9"/></g>
<g class="rite-flower">${petals}</g>
<g class="rite-cells"><g class="rite-cell first"><circle r="44"/><circle class="core" r="4"/></g>${turn(6, 44, cell)}</g>
<g class="rite-tool"><circle cy="-112" r="6"/><path d="M-3 -106L-40 6M3 -106L40 6M-22 -50A60 60 0 0 0 22 -50"/></g>
<circle class="rite-wave" r="70"/>
<g class="rite-sign"><path class="tri" d="M0 -84L78 52H-78Z"/><g class="lid"><path d="M-40 8Q0 -30 40 8Q0 46 -40 8Z"/><circle cy="8" r="14"/><circle class="core" cy="8" r="6"/></g><path class="shut" d="M-40 8Q0 34 40 8M-24 17L-30 27M0 21V33M24 17L30 27"/></g>
</svg><p></p>`;
  const text = veil.lastChild;
  text.textContent = t(key);
  const close = () => {
    veil.classList.add("gone");
    setTimeout(() => veil.remove(), 260);
  };
  veil.addEventListener("click", close);
  document.body.append(veil);
  const born = Date.now();
  // `end` is good, slow or bad; the cells are always given the time to divide.
  return (end, doneKey) => setTimeout(() => {
    veil.classList.add("done", end);
    text.textContent = t(doneKey);
    setTimeout(close, 2100);
  }, Math.max(0, RITE_MIN - (Date.now() - born)));
}

// Builds the report archive on request only (diagnostics.sh export) and shows where it went.
const createReport = async () => {
  if (!getExec() || $("btn-report").disabled) return;
  const finish = openRite("report_button");
  let end = "bad", key = "report_failed";
  try {
    await diagTap("btn-report", "export", (result) => {
      const path = String(result.stdout || "").trim().split("\n").pop();
      const good = result.code === 0 && /^\/[A-Za-z0-9_./-]+\.tar\.gz$/.test(path);
      $("v-report").textContent = good ? path : "";
      // 124: the bridge stopped waiting, the shell still writes the archive; not a failure.
      const slow = result.code === 124;
      key = good ? "report_saved" : slow ? "report_slow" : "report_failed";
      end = good ? "good" : slow ? "slow" : "bad";
      showToast(key, end === "bad");
    });
  } finally {
    finish(end, key);
  }
};

// Copies the Action button's text (diagnostics.sh status: states, versions and module ids; it
// prints no exclusion list, serial, IMEI, account or network identifier) to the clipboard.
const copyInfo = () => diagTap("btn-copy", "status", async (result) => {
  const text = String(result.stdout || "").trim();
  try {
    if (!text) throw 0;
    await navigator.clipboard.writeText(text);
    showToast("copied");
  } catch (e) {
    showToast("copy_failed", true);
  }
});

function updatePltEngineButtons() {
  $$("#plt-engine-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.engine === currentPltEngine));
  });
  renderSetHero();
}

// Settings hero: the engine, the DenyList mode and how many of the four Settings switches are on.
function renderSetHero() {
  $("v-set-engine").textContent = ({ yukiplt: "YukiPLT", bytehook: "ByteHook", lsplt: "LSPlt" })[currentPltEngine];
  $("v-set-deny").textContent = t(`denylist_mode_${currentDenylistMode}`);
  $("v-set-protect").textContent = t("set_protect_fmt", { n: TOGGLES.filter((x) => x[3] === 1 && $(toggleId(x[0])).checked).length });
  // The whole hint as a tooltip, for a line cut short by the width.
  $$(".slim .hint").forEach((h) => { h.parentNode.parentNode.title = h.textContent; });
}

function setTab(tab) {
  currentTab = tab;
  if (tab === "apps") needApps();
  ["overview", "settings", "device", "apps"].forEach((v) => { $(`view-${v}`).hidden = tab !== v; });
  $$(".tabbar button").forEach((button) => {
    if (button.dataset.tab === tab) {
      button.setAttribute("aria-current", "page");
    } else {
      button.removeAttribute("aria-current");
    }
  });
  window.scrollTo(0, 0);
  syncProcPoll();
  if (tab === "apps" && appsState === "ready") refreshRunningProcs();
}

function parseProp(text) {
  const data = {};
  text.split(/\r?\n/).forEach((line) => {
    const match = line.trim().match(/^([^=]+)=(.*)$/);
    if (!match) {
      return;
    }
    data[match[1].trim()] = match[2].trim();
  });
  return data;
}

// Numeric character references: the same text as &amp; &lt; &gt; &quot; &#39;.
function escapeHtml(text) {
  return String(text).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
}

function getExec() {
  const exec = window.NeoZygiskWebUi && window.NeoZygiskWebUi.exec;
  return typeof exec === "function" ? exec : null;
}

// ---------------------------------------------------------------------------
// Status

function normalizeStatus(status) {
  return status || "unknown";
}

function renderStatus(id, status) {
  const element = $(id);
  const normalized = normalizeStatus(status);
  element.textContent = t(normalized);
  element.className = "value";
  if (GOOD_STATUSES.has(normalized)) {
    element.classList.add("value-good");
  } else if (BAD_STATUSES.has(normalized)) {
    element.classList.add("value-danger");
  }
}

function overallTone(monitor, zygote, daemon) {
  const all = [monitor, zygote, daemon];
  if (all.every((s) => GOOD_STATUSES.has(s))) {
    return "ok";
  }
  if (BAD_STATUSES.has(monitor) || BAD_STATUSES.has(zygote)) {
    return "down";
  }
  if (all.some((s) => BAD_STATUSES.has(s))) {
    return "warn";
  }
  return "unknown";
}

function renderHero(tone) {
  const classes = { ok: "tone-ok", warn: "tone-warn", down: "tone-down", unknown: "tone-neutral" };
  $("hero").className = `hero ${classes[tone]}`;
  $("hero-title").textContent = t(`status_${tone}`);
  $("hero-sub").textContent = t(`status_${tone}_hint`);
}

function getAbiStatus(data, prefix) {
  const key = Object.keys(data).find(
    (name) => name.startsWith(`${prefix}_`) && name.endsWith("_status"),
  );
  if (!key) {
    return { rawAbi: "", status: "unknown" };
  }
  return {
    rawAbi: key.slice(prefix.length + 1, -"_status".length),
    status: data[key] || "unknown",
  };
}

function formatAbiLabel(rawAbi) {
  if (!rawAbi) {
    return "";
  }
  // The monitor names the ABI by its bitness (zygote_64_status / zygote_32_status).
  return /^(32|64)$/.test(rawAbi) ? `${rawAbi}-bit` : rawAbi;
}

function normalizeRootName(name) {
  const normalized = String(name || "").trim();
  const names = {
    apatch: "APatch",
    kernelsu: "KernelSU",
    ksu: "KernelSU",
    magisk: "Magisk",
    sukisu: "SukiSU",
  };
  return names[normalized.toLowerCase()] || normalized;
}

function formatRootInfo(rootData, fallback) {
  const name = normalizeRootName(rootData.root);
  if (!name || name === "Unknown") {
    return fallback || "-";
  }
  // "ksud 1.0.8" -> "1.0.8": the name already says which manager it is.
  const version = String(rootData.version_text || rootData.version || "").replace(/^ksud\s+/, "");
  return version ? `${name} ${version}` : name;
}

// AutoSystemBoost presence: version and state from its own module.prop and marker files.
// Values go through textContent; the version is cut to a short, printable token.
function renderAsb(asb) {
  const tile = $("t-asb");
  const installed = asb.installed === "1";
  tile.classList.toggle("is-on", installed && asb.disabled !== "1" && asb.remove !== "1");
  if (!installed) {
    $("v-asb").textContent = t("asb_absent");
    $("v-asb-sub").textContent = t("asb_hint_absent");
    return;
  }
  const version = String(asb.version || "").replace(/[^\w .()+-]/g, "").slice(0, 32);
  const state = asb.remove === "1" ? t("asb_remove") : asb.disabled === "1" ? t("asb_disabled") : t("asb_enabled");
  $("v-asb").textContent = version || "AutoSystemBoost";
  const zy = { present: "asb_zy_present", parked: "asb_zy_parked", absent: "asb_zy_absent" }[asb.zygisk];
  $("v-asb-sub").textContent = zy ? `${state} · ${t(zy)}` : state;
}

// Vendor skins report their version through their own properties; show whichever is set.
function formatRomInfo(rom) {
  const oplus = rom["ro.build.version.oplusrom.display"] || rom["ro.build.version.oplusrom"];
  if (oplus) {
    // Global OnePlus (CPH) up to 16 is OxygenOS: CPH2747_16.0.10.601(EX01) -> 16.0.10.601. From 17 the
    // same build id is ColorOS (owner's CPH2745_17.0.2.301), so the oplus name below stays.
    const ox = /^oneplus$/i.test(rom["ro.product.brand"]) && /^CPH/.test(rom["ro.product.model"]) && /_(1[0-6][\d.]{4,})/.exec(rom["ro.build.display.id"]);
    if (ox) return "OxygenOS " + ox[1];
    return /[a-z]{2,}/i.test(oplus) ? oplus : `ColorOS ${oplus.replace(/^V/i, "")}`;
  }
  const hyperos = rom["ro.mi.os.version.name"];
  if (hyperos) {
    return `HyperOS ${hyperos.replace(/^OS/i, "")}`;
  }
  const miui = rom["ro.miui.ui.version.name"];
  if (miui) {
    return `MIUI ${miui.replace(/^V/i, "")}`;
  }
  const oneui = Number(rom["ro.build.version.oneui"]);
  if (oneui > 0) {
    return `One UI ${Math.floor(oneui / 10000)}.${Math.floor(oneui / 100) % 100}`;
  }
  return "";
}

// ---------------------------------------------------------------------------
// Modules

// The daemon reports module ids under "name", with type/target/companion metadata.
// Older daemons sent a comma-separated list of ids.
function parseDaemonModules(data) {
  let list = [];
  try {
    list = data.modules_list ? JSON.parse(data.modules_list) : [];
  } catch (_) {
    list = data.modules_list.split(",");
  }
  return (Array.isArray(list) ? list : []).map((item) => typeof item === "object" && item !== null ? {
    id: String(item.name || "").trim(),
    type: item.type === "next" ? "next" : "zygisk",
    target: item.target ? String(item.target).trim() : "",
    companion: Boolean(item.companion),
  } : { id: String(item).trim(), type: "zygisk", target: "", companion: false }).filter((m) => m.id);
}

// Splits the module scan into { id, props } blocks. Markers must start a line, so a "###"
// or similar inside a module.prop description cannot break the split.
function parseModuleScan(rawText) {
  const modules = [];
  let current = null;
  rawText.split(/\r?\n/).forEach((line) => {
    if (line.startsWith(MODULE_MARKER)) {
      current = { id: line.slice(MODULE_MARKER.length).trim(), lines: [] };
      modules.push(current);
    } else if (current) {
      current.lines.push(line);
    }
  });
  return modules.filter((m) => m.id).map((m) => {
    const props = parseProp(m.lines.join("\n"));
    return {
      id: m.id,
      name: props.name || m.id,
      version: props.version || "",
      desc: props.description || "",
      // The zygisk/<abi>.so files it ships, short: "arm64 · arm32".
      off: props.kzoff === "1",
      abi: ((props.kzabi || "").match(/[\w-]+(?=\.so\b)/g) || []).map((a) => a.replace("-v8a", "").replace("eabi-v7a", "32")).join(" · "),
    };
  });
}

// Merges the filesystem scan (names, versions) with the daemon's view
// (ZN type, targets, companions) keyed by module id.
function mergeModules(scanned, reported) {
  // A module that is both (LSPosed: a Zygisk library plus ZN targets) comes as two entries.
  const byId = new Map();
  reported.forEach((m) => {
    const o = byId.get(m.id);
    byId.set(m.id, o && o.type !== m.type ? { ...(m.type === "next" ? m : o), both: true, companion: m.companion || o.companion } : m);
  });
  const merged = scanned.map((mod) => {
    const info = byId.get(mod.id);
    byId.delete(mod.id);
    return {
      ...mod,
      type: info ? info.type : "zygisk",
      target: info ? info.target : "",
      companion: info ? info.companion : false,
      both: Boolean(info && info.both),
    };
  });
  byId.forEach((info) => {
    merged.push({ id: info.id, name: info.id, version: "", ...info });
  });
  return merged;
}

// modules.status (what each module did where the daemon last asked) and the crash guard's
// suspensions: module id -> one fixed code. Anything else in the files is ignored. "rejected"
// alone comes from loaders before v3.5; since then the cause follows (API version, entry that
// never registered, NULL impl or callback).
const MODULE_STATES = new Set(["loaded", "dlopen_failed", "no_entry", "rejected", "rejected_api",
  "rejected_unregistered", "rejected_incomplete", "suspended", "skipped"]);
// cost.<id>=<µs> (load + specialize, averaged by the daemon) goes to out.cost, mem.<id>=<KB>
// (its writable pages, the daemon's estimate) to out.mem. dormant.<id>=1 (the module's own
// zygisk/dormant: not loaded into apps) replaces its last verdict. server.<id>=<code>: what it did
// in system_server (out.server); the module= lines may come from an app.
function parseModuleStatus(statusText, crashText) {
  const out = new Map();
  out.cost = new Map();
  out.mem = new Map();
  out.server = new Map();
  out.dormant = [];
  String(statusText || "").split("\n").forEach((line) => {
    const m = /^module=([A-Za-z0-9._+@-]{1,128})\|([a-z_]+)$/.exec(line.trim());
    if (m && MODULE_STATES.has(m[2])) out.set(m[1], m[2]);
    const c = /^cost\.([A-Za-z0-9._+@-]{1,128})=(\d{1,9})$/.exec(line.trim());
    if (c) out.cost.set(c[1], c[2] / 1000);
    const k = /^mem\.([A-Za-z0-9._+@-]{1,128})=(\d{1,9})$/.exec(line.trim());
    if (k) out.mem.set(k[1], k[2]);
    const s = /^server\.([A-Za-z0-9._+@-]{1,128})=([a-z_]+)$/.exec(line.trim());
    if (s && MODULE_STATES.has(s[2])) out.server.set(s[1], s[2]);
    const z = /^dormant\.([A-Za-z0-9._+@-]{1,128})=1$/.exec(line.trim());
    if (z) out.dormant.push(z[1]);
  });
  out.dormant.forEach((id) => out.set(id, "dormant"));
  String(crashText || "").split("\n").forEach((line) => {
    const m = /^suspended=([A-Za-z0-9._+@-]{1,128})$/.exec(line.trim());
    if (m) out.set(m[1], "suspended");
  });
  return out;
}

function moduleStateBadge(state) {
  if (!state) return "";
  const cls = state === "loaded" ? "badge-next" : state === "suspended" ? "badge-warn" : state === "skipped" || state === "dormant" ? "badge-zygisk" : "badge-bad";
  return `<span class="badge ${cls}" data-state="${state}">${escapeHtml(t(`ms_${state}`))}</span>`;
}

// A module of the KRILIKD FACTORY family (KriZygisk, KRINTEGRITY, KriSUFS, AutoSystemBoost),
// matched on id or name so the owner's own modules float to the top of the list.
const KRILIKD_FAMILY_RE = /krilikd|krizygisk|krintegr|krisu|autosystemboost/i;
const krilikdFamily = (m) => (KRILIKD_FAMILY_RE.test(m.id || "") || KRILIKD_FAMILY_RE.test(m.name || "")) ? 1 : 0;

function renderModules(modules) {
  const list = $("module-list");
  // No snapshot (renderFailure) means no modules: neither is read then.
  const { moduleStatus: states, scope: sc } = snapshot || {};
  // One warning banner, a line per kind: crash-suspended modules, then rejected ones (why and
  // what to do; the badge on each card names the cause).
  const names = (re) => modules.filter((m) => re.test(states.get(m.id))).map((m) => m.name).join(", ");
  const lines = [["suspended_banner", names(/^suspended$/)], ["rejected_banner", names(/^rejected/)]]
    .filter((l) => l[1]).map((l) => t(l[0], { names: l[1] }));
  const banner = $("v-suspended");
  banner.hidden = !lines.length;
  banner.textContent = lines.join("\n");
  $("v-modules-count").textContent = String(modules.length);
  if (!modules.length) {
    list.innerHTML = `<p class="empty">${escapeHtml(t("modules_none"))}</p>`;
    return;
  }

  // Owner 15.12: two quiet lines a module. The name with one state badge; the flags, if any, on
  // their own wrapping line so none is cut; then ZN target, short version, ABIs, cost and memory;
  // the description on one line. The row opens the scope sheet, which shows all of it in full (moduleInfo).
  // KRILIKD FACTORY family first, then the rest in their existing order (sort is stable).
  const ordered = [...modules].sort((a, b) => krilikdFamily(b) - krilikdFamily(a));
  list.innerHTML = ordered.map((mod) => {
    const i = moduleInfo(mod, states, sc);
    const meta = [mod.type === "next" ? i.type : "", mod.version.split(" ")[0], (mod.abi || "").replace(" · arm32", "/32").replace(/ · /g, "/"), i.cost, i.mem];
    return `<article class="module" role="button" tabindex="0" data-mod="${escapeHtml(mod.id)}"><h3 class="module-name">${escapeHtml(mod.name.replace(/^[-.\s]+(?=\S)/, ""))}</h3>${i.state}${i.flags && `<p class="module-flags">${i.flags}</p>`}<p class="module-meta">${escapeHtml(meta.filter(Boolean).join(" · "))}</p>${mod.desc ? `<p class="module-desc">${escapeHtml(mod.desc)}</p>` : ""}</article>`;
  }).join("");
}

// A module's badges: its state (one), the flags (per-app scope from scope.prop by the user,
// scope.auto by KriZygisk: +0 integrity block, -1000 trial run without system_server; the
// manager's hot "disable" switch; a companion), its type and the daemon's cost and memory.
function moduleInfo(mod, states, sc) {
  const b = (cls, key) => `<span class="badge badge-${cls}">${escapeHtml(t(key))}</span>`, auto = scopeOf("auto", mod.id, sc);
  const srv = states.server.get(mod.id);
  const cost = states.cost.get(mod.id), mem = states.mem.get(mod.id);
  return {
    state: moduleStateBadge(states.get(mod.id)),
    // Most severe first: a hold or a trial run, then off, then the informational ones.
    flags: [auto.includes("+0") && b("bad", "integrity_badge"), auto.includes("-1000") && b("warn", "canary_badge"), mod.off && b("warn", "mod_off"),
      // Loaded in an app, not in system_server: for LSPosed that reads "not installed".
      srv && srv !== "loaded" && states.get(mod.id) === "loaded" && !auto.includes("-1000") && `<span class="badge badge-warn" data-server="${srv}">system_server: ${escapeHtml(t(`ms_${srv}`))}</span>`,
      sc.prop.has(mod.id) && b("zygisk", "scope_badge"), mod.companion && b("warn", "companion")].filter(Boolean).join(""),
    type: mod.type === "next" ? (mod.both ? "Zygisk + ZN" : "ZN") + (mod.target && mod.target !== "zygote" ? " → " + mod.target : "") : "Zygisk",
    cost: cost ? t("cost", { n: cost.toFixed(1) }) : "",
    mem: mem ? t("mod_mem", { n: mem }) : "",
  };
}

// ---------------------------------------------------------------------------
// Per-app scope, crash culprit search, self-test (diagnostics.sh writes the files atomically)

const ID_RE = /^[A-Za-z0-9._-]{1,128}$/;
// "scope.prop:<id>=<tokens>" lines (grep -H) -> { prop: Map, auto: Map } of id -> "t1,t2".
function parseScope(text) {
  const out = { prop: new Map(), auto: new Map() };
  String(text).split("\n").forEach((line) => {
    const m = /^scope\.(prop|auto):([A-Za-z0-9._-]{1,128})=([0-9,+-]{1,4000})$/.exec(line.trim());
    if (m) out[m[1]].set(m[2], m[3]);
  });
  return out;
}

// The tokens of module `id` in scope.prop or scope.auto ("prop" / "auto").
const scopeOf = (file, id, sc = snapshot.scope) => (sc[file].get(id) || "").split(",");

// diagnostics.sh lines (scope, allow, ev) as one shell call that stops at the first failure.
// Calls run one after another: two edits of the same scope file never interleave.
let diagChain = Promise.resolve();
function diagRun(lines) {
  const exec = getExec();
  if (!exec) return Promise.resolve({ code: 1 });
  const run = diagChain.then(() => exec(lines.map((l) => `sh ${MODULE_DIR}/diagnostics.sh ${l}`).join(" && ")));
  diagChain = run.catch(() => {});
  return run;
}

async function diagSave(lines) {
  const ok = (await diagRun(lines)).code === 0;
  showToast(ok ? "saved" : "save_failed", !ok);
  refresh(false);
  return ok;
}

// One bottom sheet (a modal dialog) for the scope editor and the crash culprit search.
function sheet(html) {
  const d = $("sheet");
  d.innerHTML = html;
  if (!d.open) d.showModal();
}

const sheetActions = (acts) => `<div class="actions">${acts.map(([act, key]) => `<button type="button" class="button" data-act="${act}">${escapeHtml(t(key))}</button>`).join("")}</div>`;

// Not apps, but a module chosen "only for" some apps is out of these two as well: LSPosed works from
// system_server, and its manager opens inside the shell.
const SCOPE_SYSTEM = [{ appId: 1000, label: "system_server" }, { appId: 2000, label: "shell" }];
// User apps, one per app id (packages sharing it share the filter), by name.
function scopeApps() {
  const seen = new Set();
  return userApps.filter((a) => a.appId !== null && !seen.has(a.appId) && seen.add(a.appId))
    .sort((a, b) => (a.label || a.pkg).localeCompare(b.label || b.pkg));
}

let scopeMod = "", scopeMode = "";
async function openScope(id) {
  await needApps();
  const mod = snapshot.modules.find((m) => m.id === id) || { name: id };
  const tk = scopeOf("prop", id), auto = scopeOf("auto", id), held = auto.includes("+0") ? "integrity_badge" : auto.includes("-1000") ? "canary_badge" : "";
  const mode = tk.some((x) => x[0] === "+") ? "+" : tk.some((x) => x[0] === "-") ? "-" : "";
  scopeMod = id;
  scopeMode = mode;
  const i = moduleInfo(mod, snapshot.moduleStatus, snapshot.scope);
  sheet(`<h3>${escapeHtml(mod.name)}</h3><p class="module-meta"><span class="badge ${mod.type === "next" ? "badge-next" : "badge-zygisk"}">${escapeHtml(i.type)}</span>${i.state}${i.flags}${escapeHtml([mod.version, mod.abi, i.cost, i.mem].filter(Boolean).join(" · "))}</p>${mod.desc ? `<p class="hint">${escapeHtml(mod.desc)}</p>` : ""}${held ? `<p class="hint">${escapeHtml(t(held))}</p>${sheetActions([["allow", "allow"]])}` : ""}<div class="segmented" id="sc-mode">${["", "+", "-"].map((m, i) =>
    `<button type="button" data-m="${m}" aria-pressed="${m === mode}">${escapeHtml(t(["scope_all", "scope_only", "scope_except"][i]))}</button>`).join("")}</div>` +
    `<div class="list sheet-list"${mode ? "" : " hidden"}>${SCOPE_SYSTEM.concat(scopeApps()).map((a) => `<label class="toggle-row slim"><span class="strong">${escapeHtml(a.label || a.pkg)}</span>` +
    `<input type="checkbox" value="${a.appId}"${tk.includes(mode + a.appId) ? " checked" : ""}><span class="switch" aria-hidden="true"></span></label>`).join("")}</div>` +
    sheetActions([["close", "cancel"], ["save", "save"]]));
}

// All apps: no line. Only selected: +ids (none selected: +0, nowhere). All except: -ids.
function saveScope() {
  const m = $("sheet").querySelector('#sc-mode [aria-pressed="true"]').dataset.m;
  const ids = [...$("sheet").querySelectorAll("input:checked")].map((i) => m + i.value).join(",");
  const v = m ? ids || (m === "+" ? "+0" : "") : "";
  $("sheet").close();
  if (ID_RE.test(scopeMod) && /^[0-9,+-]*$/.test(v)) diagSave([`scope scope.prop ${scopeMod} set ${v}`]);
}

// Crash culprit search: half of the suspects get -appId in scope.auto, the user launches the app
// and answers. Still crashing: the culprit is in the other half; not: in this half. One suspect
// left switched off and no crash: found; everything off and still a crash: not a module.
let bis = null;   // { appId, sus: suspected module ids, off: ids that have our entry now }
let bisApp = 0;   // the app of the last result, for "exclude"
function bisSet(want, note) {
  const tk = "-" + bis.appId, lines = bis.off.filter((id) => !want.includes(id)).map((id) => `scope scope.auto ${id} del ${tk}`)
    .concat(want.filter((id) => !bis.off.includes(id)).map((id) => `scope scope.auto ${id} add ${tk}`));
  bis.off = want;
  return diagRun(lines.concat(`ev bisect ${bis.appId} ${note || want.join(",")}`));
}

function bisStep() {
  bisSet(bis.sus.slice(0, Math.ceil(bis.sus.length / 2)));
  sheet(`<h3>${escapeHtml(t("bis_ask", { n: bis.sus.length }))}</h3>${sheetActions([["crash", "yes"], ["fine", "no"], ["close", "cancel"]])}`);
}

function bisAnswer(crashed) {
  const off = bis.off;
  bis.sus = crashed ? bis.sus.slice(off.length) : off;
  if (bis.sus.length && (crashed || off.length > 1)) return bisStep();
  const id = crashed ? "" : off[0], mod = snapshot.modules.find((m) => m.id === id);
  scopeMod = id;
  bisApp = bis.appId;
  bisEnd(id ? "found " + id : "none");
  sheet(`<h3>${escapeHtml(id ? t("bis_found", { m: mod ? mod.name : id }) : t("bis_none"))}</h3>${sheetActions(id ? [["exclude", "bis_exclude"], ["close", "cancel"]] : [["close", "cancel"]])}`);
}

// Removes every entry the search wrote (end, cancel, sheet closed).
function bisEnd(note) {
  if (bis && bis.off.length) bisSet([], note);
  else if (bis && note) diagRun([`ev bisect ${bis.appId} ${note}`]);
  bis = null;
}

// Bisect entries (-appId other than -1000 in scope.auto) exist only while the search runs: any
// left by a page closed mid-search go at the next refresh.
function cleanBisect() {
  if (bis) return;
  const lines = [];
  snapshot.scope.auto.forEach((v, id) => v.split(",").forEach((tk) => {
    if (/^-\d+$/.test(tk) && tk !== "-1000") lines.push(`scope scope.auto ${id} del ${tk}`);
  }));
  if (lines.length) diagRun(lines.concat("ev bisect_cleanup"));
}

function sheetClick(event) {
  const b = event.target.closest("button");
  if (!b) return;
  if (b.dataset.m !== undefined) {
    $$("#sc-mode button").forEach((x) => x.setAttribute("aria-pressed", String(x === b)));
    $("sheet").querySelector(".sheet-list").hidden = !b.dataset.m;
    // "Only selected" keeps the module in the system unless the user takes it out; "all except" starts without them.
    if (b.dataset.m !== scopeMode) SCOPE_SYSTEM.forEach((a) => {
      $("sheet").querySelector(`input[value="${a.appId}"]`).checked = scopeOf("prop", scopeMod).includes(b.dataset.m + a.appId) ||
        (b.dataset.m === "+" && !scopeOf("prop", scopeMod).some((x) => x[0] === "+"));
    });
    scopeMode = b.dataset.m;
  } else if (b.dataset.app) {
    const sus = snapshot.modules.filter((m) => !m.off && ID_RE.test(m.id) && !scopeOf("auto", m.id).includes("+0")).map((m) => m.id);
    if (!sus.length) { $("sheet").close(); showToast("modules_none", true); return; }
    bis = { appId: Number(b.dataset.app), sus, off: [] };
    bisStep();
  } else {
    const act = b.dataset.act;
    if (act === "save") saveScope();
    else if (act === "allow") {
      $("sheet").close();
      diagSave([`allow ${scopeMod}`]);
    }
    else if (act === "crash" || act === "fine") bisAnswer(act === "crash");
    else if (act === "exclude") {
      $("sheet").close();
      diagSave([`scope scope.prop ${scopeMod} add -${bisApp}`, `ev bisect_exclude ${scopeMod} ${bisApp}`]);
    } else $("sheet").close();
  }
}

async function openBisect() {
  await needApps();
  sheet(`<h3>${escapeHtml(t("bis_pick"))}</h3><div class="list sheet-list">${scopeApps().map((a) =>
    `<button type="button" class="pick" data-app="${a.appId}">${escapeHtml(a.label || a.pkg)}</button>`).join("")}</div>${sheetActions([["close", "cancel"]])}`);
}

function moduleClick(event) {
  const row = event.target.closest("[data-mod]");
  if (row && ID_RE.test(row.dataset.mod) && (event.type === "click" || event.key === "Enter" || event.key === " ")) {
    event.preventDefault();
    openScope(row.dataset.mod);
  }
}

// diagnostics.sh selftest: verdict=ok|warn|fail and the first note as the reason.
const selfTest = () => diagTap("btn-selftest", "selftest " + currentLang, (result) => {
  const o = parseProp(String(result.stdout || ""));
  $("v-report").textContent = t({ ok: "st_ok", warn: "st_warn" }[o.verdict] || "st_fail") + (o.reason ? ": " + o.reason : "");
});

// ---------------------------------------------------------------------------
// Status command

// A missing or broken section reads as "".
function decodeBase64Utf8(b64) {
  try {
    return new TextDecoder().decode(Uint8Array.from(atob((b64 || "").replace(/\s+/g, "")), (c) => c.charCodeAt(0)));
  } catch (_) {
    return "";
  }
}

function parseSectionOutput(stdout) {
  const sections = {};
  let currentSection = null;
  const buffer = [];

  for (const line of stdout.split("\n")) {
    const trimmed = line.trim();
    if (trimmed.startsWith("---") && trimmed.endsWith("---") && trimmed.length > 6) {
      if (currentSection) {
        sections[currentSection] = buffer.join("");
        buffer.length = 0;
      }
      currentSection = trimmed.slice(3, -3);
    } else if (currentSection && trimmed.length > 0) {
      buffer.push(trimmed);
    }
  }
  if (currentSection) {
    sections[currentSection] = buffer.join("");
  }

  return {
    prop: decodeBase64Utf8(sections.PROP),
    root: decodeBase64Utf8(sections.ROOT),
    rom: decodeBase64Utf8(sections.ROM),
    config: decodeBase64Utf8(sections.CONFIG),
    modules: decodeBase64Utf8(sections.MODULES),
    watch: decodeBase64Utf8(sections.WATCH),
    hiding: decodeBase64Utf8(sections.KH),
    krk: decodeBase64Utf8(sections.KRK),
    crash: decodeBase64Utf8(sections.CP),
    moduleStatus: decodeBase64Utf8(sections.MS),
    asb: decodeBase64Utf8(sections.ASB),
    mem: decodeBase64Utf8(sections.MEM),
    monitorMode: decodeBase64Utf8(sections.MM).trim(),
    guard: decodeBase64Utf8(sections.BG),
    apply: decodeBase64Utf8(sections.AP),
    scope: decodeBase64Utf8(sections.SC),
    launch: decodeBase64Utf8(sections.LS),
  };
}

function unifiedStatusCommand() {
  return [
    'dump_all() {',
    'echo "---PROP---"',
    `base64 < ${PROP_PATH} 2>/dev/null`,
    'echo "---ROOT---"',
    '{',
    // The manager's own tool names its version; a missing tool leaves v empty.
    'r=Unknown',
    // Strongest sign first, so that the usual phone needs one pidof and not three.
    // FinaSU: its ksud carries its own Zygisk (the KernelSU Next app may still be installed next to it).
    // KernelSU Next: its manager's data dir, the same sign the daemon uses (root_impl.c).
    'if pidof magiskd >/dev/null 2>&1; then r=Magisk',
    'elif [ -d /data/adb/ksu ]; then r=KernelSU; if grep -qa -m 1 folkzygisk /data/adb/ksud 2>/dev/null; then r=FinaSU; elif [ -d /data/user_de/0/com.rifsxd.ksunext ]; then r=KSUN; elif [ -d /data/user_de/0/me.weishu.kernelsu ]; then :; elif [ -d /data/user_de/0/com.sukisu.nova ]; then r="SukiSU Nova"; elif [ -d /data/user_de/0/com.sukisu.ultra ]; then r="SukiSU Ultra"; fi',
    'elif pidof fpd >/dev/null 2>&1; then r=FolkPatch',
    'elif pidof apd >/dev/null 2>&1; then r=APatch',
    'fi',
    'echo "root=$r"',
    'case $r in *Patch) v=$(apd -V 2>/dev/null) ;; KernelSU|KSUN|FinaSU|SukiSU*) v=$(ksud -V 2>/dev/null) ;; Magisk) v=$(magisk -v 2>/dev/null) ;; esac',
    'v=${v%%"\n"*}',  // the first line: a real newline between the shell's quotes
    '[ -n "$v" ] && echo "version_text=$v"',
    '} | base64',
    'echo "---ROM---"',
    '{',
    // One getprop for all keys; SDK, ABI and kernel stand in for the daemon's values when it is not running.
    "getprop | sed -nE '/^\\[ro\\.(build\\.(version\\.(oplusrom(\\.display)?|oneui|sdk)|display\\.id)|mi\\.os\\.version\\.name|miui\\.ui\\.version\\.name|product\\.(brand|model|cpu\\.(abi|abilist32)))\\]:/s/^\\[([^]]*)\\]: \\[(.+)\\]$/\\1=\\2/p'",
    'echo "uname_r=$(uname -r)"',
    '} | base64',
    'echo "---ASB---"',
    '{',
    `a=${ASB_MODULE_DIR}`,
    'if [ -f "$a/module.prop" ]; then',
    'echo "installed=1"',
    'sed -n "s/^version=/version=/p;s/^versionCode=/version_code=/p" "$a/module.prop" | head -n 2',
    '[ -f "$a/disable" ] && echo "disabled=1"',
    '[ -f "$a/remove" ] && echo "remove=1"',
    'if [ -f "$a/zygisk/arm64-v8a.so" ] || [ -f "$a/zygisk/armeabi-v7a.so" ]; then echo "zygisk=present"',
    'elif [ -d "$a/zygisk.off" ]; then echo "zygisk=parked"',
    'else echo "zygisk=absent"; fi',
    'else',
    'echo "installed=0"',
    'fi',
    '} | base64',
    'echo "---CONFIG---"',
    `base64 < ${CONFIG_PATH} 2>/dev/null`,
    'echo "---MODULES---"',
    '{',
    'for d in /data/adb/modules/*; do',
    '[ -d "$d" ] || continue',
    '[ -f "$d/remove" ] && continue',
    '[ -f "$d/zygisk/arm64-v8a.so" ] || [ -f "$d/zygisk/armeabi-v7a.so" ] || [ -f "$d/zygisk/x86_64.so" ] || [ -f "$d/zygisk/x86.so" ] || [ -f "$d/zygisk/riscv64.so" ] || [ -f "$d/zn_modules.txt" ] || continue',
    `echo "${MODULE_MARKER}\${d##*/}"`,
    'cat "$d/module.prop" 2>/dev/null',
    'k=; for f in "$d"/zygisk/*; do [ -e "$f" ] && k="${k:+$k }${f##*/}"; done',
    'echo; echo kzabi=$k; [ -f "$d/disable" ] && echo kzoff=1',
    'done',
    '} | base64',
    'echo "---WATCH---"',
    `base64 < ${WATCH_STATUS_PATH} 2>/dev/null`,
    'echo "---KH---"',
    `base64 < ${KH_STATUS_PATH} 2>/dev/null`,
    // The KRILIKD kernel's own answers: what it was built with, and whether the exec gate has a node.
    'echo "---KRK---"',
    `{ cat /sys/kernel/krilikd/caps; [ -e /dev/krilikd_exec_gate ] && echo node=1; sed 's/^/lkm=/' ${CONFIG_DIR}/exec_gate_lkm; } 2>/dev/null | base64`,
    'echo "---CP---"',
    `base64 < ${CONFIG_DIR}/crash_protection.status 2>/dev/null`,
    'echo "---MS---"',
    `base64 < ${CONFIG_DIR}/modules.status 2>/dev/null`,
    'echo "---BG---"',
    `base64 < ${CONFIG_DIR}/boot_guard.status 2>/dev/null`,
    'echo "---AP---"',
    // ksud runs only when an update waits for a restart: its help text says if soft reboot exists.
    `{ if [ -f ${MODULE_DIR}/.apply_pending ]; then echo pending=1; K=ksud; command -v ksud >/dev/null 2>&1 || K=/data/adb/ksud; $K 2>&1 | grep -q soft-reboot && echo soft=1; fi; } | base64`,
    'echo "---SC---"',
    `(cd ${CONFIG_DIR} && grep -H . scope.prop scope.auto) 2>/dev/null | base64`,
    'echo "---LS---"',
    `base64 < ${CONFIG_DIR}/launch.status 2>/dev/null`,
    'echo "---MM---"',
    `base64 < ${CONFIG_DIR}/monitor_mode 2>/dev/null`,
    'echo "---MEM---"',
    // Proportional memory (PSS, shared pages split between their users) of KriZygisk's own
    // processes: monitor, daemons and companions. One ps call; RSS where smaps_rollup is absent.
    // The shell reads a pipe one byte at a time: sed first drops the lines that cannot match.
    "ps -A -o pid,args 2>/dev/null | sed -nE '/kzmon|kzd|kzc-|zygisk/p' | while read -r pid a rest; do",
    'n=${a##*/}',
    // kzmon/kzd/kzc- are the names of v4.7 and later; the three that follow are what v4.6 and
    // earlier installed, so the card still adds up right after an upgrade, before the reboot
    // that replaces the running processes.
    'case "$n" in kzmon32|kzmon64|kzd32|kzd64|kzc-*|zygisk-ptrace32|zygisk-ptrace64|zygiskd32|zygiskd64|zygiskd32-*|zygiskd64-*) ;; *) continue ;; esac',
    'k=; while read -r x y z; do [ "$x" = Pss: ] && { k=$y; break; }; done 2>/dev/null < /proc/$pid/smaps_rollup',
    '[ -n "$k" ] || while read -r x y z; do [ "$x" = VmRSS: ] && { k=$y; break; }; done 2>/dev/null < /proc/$pid/status',
    '[ -n "$k" ] && echo "$n $k"',
    'done | base64',
    '}',
    'dump_all',
  ].join("\n");
}

// ---------------------------------------------------------------------------
// Refresh

function showToast(key, isError = false) {
  const toast = $("toast");
  toast.textContent = t(key);
  toast.className = `toast${isError ? " error" : ""}`;
  if (toastTimer) {
    clearTimeout(toastTimer);
  }
  toastTimer = setTimeout(() => {
    toast.className = "toast hidden";
  }, isError || toast.textContent.length > 40 ? 2600 : 1200);
}

function setLoading(loading) {
  refreshing = loading;
  $("btn-reload").disabled = loading;
  $("btn-reload").classList.toggle("loading", loading);
}

async function refresh(showSuccessToast) {
  if (refreshing) {
    return;
  }
  const exec = getExec();
  if (!exec) {
    snapshot = null;
    appsState = "failed";
    renderOverview();
    renderApps();
    showToast("bridge_missing", true);
    return;
  }

  setLoading(true);
  try {
    // Never read config.prop while a write is still in flight.
    await configWrite;
    const writeBeforeRead = configWrite;
    const result = await exec(unifiedStatusCommand());
    if (result.code !== 0 && !result.stdout) {
      snapshot = null;
      renderOverview();
      showToast(String(result.stderr).includes("No supported") ? "bridge_missing" : "load_failed", true);
      return;
    }

    const sections = parseSectionOutput(result.stdout);
    const data = parseProp(sections.prop);
    snapshot = {
      data,
      root: parseProp(sections.root),
      rom: parseProp(sections.rom),
      asb: parseProp(sections.asb),
      modules: mergeModules(parseModuleScan(sections.modules), parseDaemonModules(data)),
      watch: parseProp(sections.watch),
      hiding: parseProp(sections.hiding),
      krk: parseProp(sections.krk),
      gateOff: /^exec_gate=(off|0)$/m.test(sections.config),
      crash: sections.crash,
      moduleStatus: parseModuleStatus(sections.moduleStatus, sections.crash),
      mem: parseMemory(sections.mem),
      monitorMode: sections.monitorMode,
      guard: parseProp(sections.guard),
      apply: parseProp(sections.apply),
      scope: parseScope(sections.scope),
      launch: parseProp(sections.launch),
    };
    cleanBisect();
    renderOverview();

    // A toggle queued while the status command ran is newer than what it read, so keep
    // the UI state instead of overwriting it with the stale config.prop snapshot.
    const config = parseProp(sections.config);
    if (configWrite === writeBeforeRead) {
      TOGGLES.forEach(([name, key, on]) => {
        const v = config[key || name];
        $(toggleId(name)).checked = on ? v !== "0" : v === "1";
      });
      if (TOGGLES.some((x) => x[3] === 3 && $(toggleId(x[0])).checked)) $("exp-group").open = true;
      sortToggleRows();
      currentDenylistMode = ["0", "1", "2"].includes(config.denylist_mode) ? config.denylist_mode : "2";
      updateDenylistButtons();
      currentPltEngine = ["yukiplt", "bytehook", "lsplt"].includes(config.plt_engine)
        ? config.plt_engine
        : "yukiplt";
      updatePltEngineButtons();
      // off/0 is the only value that keeps unmounting in KriZygisk; everything else (auto, on, 1,
      // unset, unknown) means kernel-where-it-can, which the two-way control shows as Auto.
      currentKernelHiding = ["off", "0"].includes(config.kernel_hiding) ? "off" : "auto";
      updateKernelHidingButtons();
    }
    // No app toggle can run before the first read, so a write of another key queued meanwhile
    // leaves the exclude_apps just read current.
    if (configWrite === writeBeforeRead || !configLoaded) {
      configLoaded = true;
      savedExcluded = new Set(
        (config.exclude_apps || "").split(",").map((p) => p.trim()).filter(Boolean),
      );
      excludedApps = new Set(savedExcluded);
      savedExcludeUnmount = config.exclude_unmount !== "0";
      if (!initialExcluded) {
        initialExcluded = new Set(savedExcluded);
      }
    }

    if (appsWanted && (appsState !== "ready" || showSuccessToast)) {
      await loadApps();
    } else {
      renderApps();
    }

    if (showSuccessToast) {
      showToast("reloaded");
    }
  } finally {
    setLoading(false);
  }
}

function renderOverview() {
  if (!snapshot) {
    renderFailure();
    return;
  }
  const { data, root, rom, modules } = snapshot;

  const rootText = formatRootInfo(root, data.root_implementation);
  // Device tiles: the name large, the version on one small line under it.
  const rootName = normalizeRootName(root.root);
  const split = rootName && rootName !== "Unknown" && rootText.startsWith(rootName + " ");
  $("v-root").textContent = split ? rootName : rootText;
  // "3.4.2-402-g4db69eac (uapi: 6)" -> "3.4.2-402-g4db69eac · uapi 6", up to two lines.
  tileSub("v-root").textContent = split ? rootText.slice(rootName.length + 1).replace(/\s*\(uapi:\s*(\d+)\)/, " · uapi $1") : "";
  const romText = formatRomInfo(rom);
  $("v-rom").textContent = romText || "Android";
  renderAsb(snapshot.asb || {});
  // Without the daemon (safe mode, not started) the ROM section's values fill the tiles.
  const kernel = String(data.device_kernel || rom.uname_r || "-"), dash = kernel.indexOf("-");
  $("v-kernel").textContent = dash > 0 ? kernel.slice(0, dash) : kernel;
  tileSub("v-kernel").textContent = dash > 0 ? kernel.slice(dash + 1) : "";
  $("v-sdk").textContent = data.device_sdk || rom["ro.build.version.sdk"] || "-";
  $("v-abi").textContent = data.device_abi || rom["ro.product.cpu.abi"] || "-";
  // The header carries the house slogan like KRINTEGRITY / KriSUSFS (owner 29.12); the module's
  // release moves to the Device page's line beside SDK and ABI, the root manager to the Root tile.
  $("v-module").textContent = shortVersion(data.version) || "-";

  const monitor = normalizeStatus(data.monitor_status);
  const zygote = getAbiStatus(data, "zygote");
  const daemon = getAbiStatus(data, "daemon");
  const abiLabel = formatAbiLabel(zygote.rawAbi || daemon.rawAbi);
  const abiPart = abiLabel ? ` (${abiLabel})` : "";
  $("l-zygote").textContent = `${t("zygote")}${abiPart}`;
  $("l-daemon").textContent = `${t("daemon")}${abiPart}`;
  renderStatus("v-monitor", monitor);
  // With the KRILIKD exec gate the monitor does not trace init; module.prop keeps "tracing"
  // for compatibility, the label says what actually happens.
  if (monitor === "tracing" && snapshot.monitorMode === "exec_gate") {
    $("v-monitor").textContent = t("exec_gate");
  } else if (monitor === "tracing" && snapshot.monitorMode === "init_agent") {
    $("v-monitor").textContent = t("init_agent");
  }
  // KRILIKD caps list EXECGATE, yet /dev/krilikd_exec_gate is missing: ptrace works, say why.
  if (data.monitor_gate_fallback === "no_node") {
    $("v-monitor").textContent += ` · ${t("gate_no_node")}`;
  }
  renderStatus("v-zygote", zygote.status);
  renderStatus("v-daemon", daemon.status);
  const tone = overallTone(monitor, zygote.status, daemon.status);
  renderHero(tone);
  // A 32-bit Zygote next to the 64-bit one runs its apps without modules (KriZygisk installs the
  // primary ABI only): said in place of "every component is injected".
  if (tone === "ok" && rom["ro.product.cpu.abilist32"] && data.zygote_64_status) {
    $("hero-sub").textContent = t("abi32");
  }
  renderSafeMode(snapshot.guard || {});
  renderApplyPending(snapshot.apply || {});

  renderModules(modules);
  renderWatch(snapshot.watch, snapshot.launch);
  renderHiding(snapshot.hiding);
  renderKrilikd(snapshot);
  renderMemory(snapshot.mem);
}

// "v2.6-kri.1 (433-c58f29e-release)" from older builds reads as "v2.6-kri.1"; the build number
// and commit are in the ZIP name and the logs.
function shortVersion(version) {
  return String(version || "").replace(/\s*\([^)]*\)\s*$/, "").slice(0, 40);
}

// Lines "<process name> <kB>" from the MEM section. Anything else is ignored.
function parseMemory(text) {
  const m = { monitor: 0, daemon: 0, companion: 0, companions: 0, total: 0 };
  for (const line of String(text || "").split("\n")) {
    const r = /^(kzmon(?:32|64)|kzd(?:32|64)|kzc-\S+|zygisk-ptrace(?:32|64)|zygiskd(?:32|64)(?:-\S+)?)\s+(\d{1,9})$/.exec(
      line.trim(),
    );
    if (!r) continue;
    const name = r[1];
    const kb = Number(r[2]);
    // A companion is "kzc-<module>", or "zygiskd<abi>-<module>" from v4.4 and earlier. The
    // first shape is why this card read no companions at all between v4.5 and v4.6.
    if (name.startsWith("kzmon") || name.startsWith("zygisk-ptrace")) m.monitor += kb;
    else if (name.startsWith("kzc-") || name.includes("-")) { m.companion += kb; m.companions += 1; }
    else m.daemon += kb;
    m.total += kb;
  }
  return m;
}

function renderMemory(m) {
  const el = $("v-mem");
  if (!m || !m.total) {
    el.hidden = true;
    el.textContent = "";
    return;
  }
  const mb = (kb) => new Intl.NumberFormat(currentLang, { minimumFractionDigits: 1, maximumFractionDigits: 1 }).format(kb / 1024);
  const parts = [t("mem", { m: mb(m.total) }), t("mem_parts", { a: mb(m.monitor), b: mb(m.daemon) })];
  if (m.companions) parts.push(t("mem_comp", { c: mb(m.companion) }));
  el.textContent = parts.join(" · ");
  el.hidden = false;
}

// Boot guard (diagnostics.sh): this boot runs without Zygisk after boots that did not complete,
// or without KriZygisk because another Zygisk is enabled ("rival": nothing to retry here).
function renderSafeMode(g) {
  const safe = g.state === "safe";
  $("v-safe").hidden = !safe;
  if (g.state === "rival") {
    $("hero").className = "hero tone-warn";
    $("hero-title").textContent = t("rival_title");
    $("hero-sub").textContent = t("rival_hint", { p: String(g.rival || "?").slice(0, 80) });
  }
  if (!safe) return;
  const n = /^\d{1,3}$/.test(String(g.failed_boots || "")) ? g.failed_boots : "2";
  $("hero").className = "hero tone-warn";
  $("hero-title").textContent = t("safe_title");
  $("hero-sub").textContent = t("safe_hint", { n });
}

// An update installed live (hotinstall.sh): the old version runs until Android restarts.
function renderApplyPending(a) {
  const pending = a.pending === "1";
  $("v-apply").hidden = !pending;
  if (!pending) return;
  const soft = a.soft === "1";
  $("v-apply-text").textContent = t(soft ? "apply_hint" : "apply_hint_reboot");
  $("btn-apply").hidden = !soft;
}

async function applyUpdate() {
  const exec = getExec();
  const button = $("btn-apply");
  if (!exec || button.disabled) return;
  if (button.dataset.armed !== "1") {
    button.dataset.armed = "1";
    button.textContent = t("apply_confirm");
    setTimeout(() => { button.dataset.armed = ""; button.textContent = t("apply_now"); }, 4000);
    return;
  }
  button.disabled = true;
  showToast("apply_started");
  try { await exec("K=ksud; command -v ksud >/dev/null 2>&1 || K=/data/adb/ksud; $K soft-reboot >/dev/null 2>&1 &"); } finally { button.disabled = false; }
}

function clearSafeMode() {
  return diagTap("btn-safe-retry", "guard-clear", (result) => {
    const good = result.code === 0;
    if (good) $("v-safe").hidden = true;
    showToast(good ? "safe_cleared" : "load_failed", !good);
  });
}

function renderFailure() {
  renderStatus("v-monitor", "unknown");
  renderStatus("v-zygote", "unknown");
  renderStatus("v-daemon", "unknown");
  renderHero("unknown");
  $("v-module").textContent = "-";
  $("v-root").textContent = "-";
  $("v-kernel").textContent = "-";
  tileSub("v-root").textContent = tileSub("v-kernel").textContent = "";
  $("v-asb").textContent = "-";
  $("v-asb-sub").textContent = "";
  $("t-asb").classList.remove("is-on");
  $("v-sdk").textContent = "-";
  $("v-abi").textContent = "-";
  $("l-zygote").textContent = t("zygote");
  $("l-daemon").textContent = t("daemon");
  renderModules([]);
  renderWatch({}, {});
  renderHiding({});
  renderKrilikd({ krk: {}, data: {}, rom: {} });
  renderMemory(null);
  renderSafeMode({});
}

// The KRILIKD kernel on the Device page. Texts are Russian and English only, like the stack card of
// the neighbours (KRILIKD-kernel docs/stack): every other language shows English.
const KRK_TEXT = {
  ru: { name: "Ядро KRILIKD", caps: "Контракт", parts: "Компоненты", gate: "Шлюз exec",
    newer: "новее модуля: обновите KriZygisk", older: "нет: ядро старше контракта", bad: "файл повреждён",
    on: "в работе", none: "не собран в ядро", off: "выключен в config.prop", no_node: "собран, но нет узла", open: "узел не открылся",
    protocol: "другая версия протокола", refused: "ядро отказало", safe: "выключен ядром: Zygote часто падал" },
  en: { name: "KRILIKD kernel", caps: "Contract", parts: "Components", gate: "Exec gate",
    newer: "newer than the module: update KriZygisk", older: "none: the kernel is older than it", bad: "damaged file",
    on: "in use", none: "not built into the kernel", off: "off in config.prop", no_node: "built in, but no device node", open: "the node did not open",
    protocol: "another protocol version", refused: "refused by the kernel", safe: "switched off by the kernel: Zygote kept crashing" },
};

// /sys/kernel/krilikd/caps by the kernel's rules (docs/krilikd-caps.md; tested on its samples):
// "ok" for contract 1 with a proper stack_id, "newer" for a later contract, "older" for a KRILIKD
// kernel from before the file, "bad" for anything else, "" for another kernel.
function krkState(k, kernel) {
  if (k.contract === undefined) return /KRILIKD/i.test(kernel) || (k.node && !/^loaded/.test(k.lkm || "")) ? "older" : "";
  if (/^\d{1,4}$/.test(k.contract) && +k.contract > 1) return "newer";
  return k.contract === "1" && /^(unknown|k-[0-9a-f]{12})$/i.test(k.stack_id || "unknown") ? "ok" : "bad";
}

function renderKrilikd({ krk, gateOff, monitorMode, data, rom }) {
  const T = KRK_TEXT[currentLang] || KRK_TEXT.en;
  const state = krkState(krk, `${data.device_kernel} ${rom.uname_r}`);
  $("krk").hidden = !state;
  $("l-kh").textContent = state ? T.name : t("kernel_hiding");
  $("v-kh-current").hidden = !!state;
  $("v-krk").hidden = !state;
  if (!state) return;
  const tokens = state === "ok" ? (krk.tokens || "").split(" ").filter((x) => /^[A-Z0-9_]{1,16}$/.test(x)) : [];
  const why = monitorMode === "exec_gate" ? "on" : data.monitor_gate_fallback || (/safemode/.test(monitorMode) ? "safe" : gateOff ? "off"
    : state === "ok" && !tokens.includes("EXECGATE") && !krk.node ? "none" : "");
  const good = state === "ok";
  $("v-krk").textContent = good ? krk.stack_id || "-" : state === "newer" ? krk.contract : "!";
  const rows = [[T.caps, good ? "1" : `${state === "newer" ? `${krk.contract}, ` : ""}${T[state]}`, good ? "" : "warn"],
    [T.gate, T[why] || "-", why === "on" ? "good" : why && why !== "off" && why !== "none" ? "warn" : ""]];
  if (tokens.length) rows.push([T.parts, tokens.map((x) => (x === "ARB" && krk.arb === "off" ? "ARB (off)" : x)).join(" · "), ""]);
  rows.push([t("kernel_hiding"), "", ""]);  // the heading of the switch below
  $("krk").replaceChildren(...rows.map(([k, v, tone]) => {
    const row = document.createElement("div"), a = document.createElement("span"), b = document.createElement("span");
    row.className = "kv-row"; a.className = "label"; b.className = "kv-value";
    a.textContent = k; b.textContent = v; b.dataset.tone = tone;
    row.append(a, b);
    return row;
  }));
}

// kernel_hiding.status: fixed codes from the daemon; the SUSFS version is shown only when it has
// a version's shape. A missing file (older daemon, not started yet) hides the tile.
function renderHiding(h) {
  const owner = code(h.unmount_owner);
  const tile = $("t-hiding");
  tile.hidden = owner !== "kernel" && owner !== "krizygisk";
  if (tile.hidden) {
    $("v-hiding").textContent = "-";
    $("v-hiding-sub").textContent = "";
    return;
  }
  const kernel = owner === "kernel";
  const version = /^[A-Za-z0-9._-]{1,32}$/.test(String(h.susfs_version || "")) ? h.susfs_version : "";
  const susfs = kernel && code(h.susfs) === "detected" ? `SUSFS${version ? ` ${version}` : ""}` : "";
  $("v-hiding").textContent = kernel ? t("hiding_kernel") : "KriZygisk";
  $("v-hiding").dataset.tone = kernel ? "good" : "";
  $("v-hiding-sub").textContent = susfs || t(kernel ? "hiding_sub_kernel" : "hiding_sub_own");
}

// ---------------------------------------------------------------------------
// Watcher status (read only on open and on manual refresh)

// A counter from a status file: digits only, anything else shows as "-".
function count(value) {
  return /^[0-9]{1,12}$/.test(String(value || "")) ? String(value) : "-";
}

function code(value) {
  return String(value || "").replace(/[^a-z0-9_]/g, "");
}

function renderWatch(w, l) {
  // launch.status: sampled app starts; {s} = found no module scoped to the app and did not ask (v4.2).
  const m = count(l.median_us);
  $("v-launch").textContent = m === "-" ? "-" : t("launch_v", { m, s: count(l.skipped_samples || "0"), n: count(l.samples) });
  const mode = code(w.watcher_mode);
  $("v-watch-mode").textContent = mode ? t(`wm_${mode}`) : t("wm_missing");
  $("v-watch-mode").dataset.tone = mode === "inotify" ? "good" : (mode ? "warn" : "");
  const state = code(w.watcher_watch_state);
  $("v-watch-state").textContent = state ? t(`ws_${state}`) : "-";
  const result = code(w.last_result) || "none";
  const error = code(w.last_error);
  $("v-watch-last").textContent = t(`wr_${result}`) + (error && error !== "none" ? ` · ${t(`we_${error}`)}` : "");
  $("v-watch-last").dataset.tone = result === "error" ? "bad" : "";
  // count() gives digits or "-", the names come from I18N: safe as markup.
  const cells = (list) => (mode ? list.map(([k, v]) => `<div><b${k === "wc_errors" && v !== "-" && +v > 0 ? ' data-tone="bad"' : ""}>${v}</b><span>${t(k)}</span></div>`).join("") : "-");
  $("v-watch-reloads").innerHTML = cells([["wc_total", count(w.reload_total)], ["wc_applied", count(w.reload_success)],
    ["wc_unchanged", count(w.reload_unchanged)], ["wc_errors", count(w.reload_error)]]);
  $("v-watch-events").innerHTML = cells([["wc_merged", count(w.coalesced_events_total)], ["wc_overflows", count(w.overflow_total)],
    ["wc_rewatches", count(w.rewatch_total)]]);
}

// ---------------------------------------------------------------------------
// Config writes

// Writes one key of config.prop atomically, keeping every other key. Callers must pass a
// value made only of [A-Za-z0-9_.,] so it can sit inside single quotes.
function setConfigValue(key, value) {
  const exec = getExec();
  if (!exec || !/^[A-Za-z0-9_.,]*$/.test(value)) {
    return Promise.resolve({ code: 1 });
  }
  const cmd =
    `mkdir -p ${CONFIG_DIR} && ` +
    `{ if [ -f ${CONFIG_PATH} ]; then grep -v '^${key}=' ${CONFIG_PATH}; fi; ` +
    `printf '${key}=${value}\\n'; } > ${CONFIG_PATH}.tmp && ` +
    `mv ${CONFIG_PATH}.tmp ${CONFIG_PATH} && chmod 0644 ${CONFIG_PATH} && ` +
    `(chcon u:object_r:system_file:s0 ${CONFIG_PATH} 2>/dev/null || true) && ` +
    `(chown system:system ${CONFIG_PATH} 2>/dev/null || true)`;
  // An exclusion write also reads the tick it happened at and the running apps (live badges).
  return exec(key === "exclude_apps" || key === "exclude_unmount" ? `${cmd} && echo "---PROCS---" && {\n${runningProcsCommand()}\n}` : cmd);
}

// Queues a write; getValue runs when the write starts, so it always sees the latest state.
function queueConfigWrite(key, getValue) {
  const run = configWrite.then(() => setConfigValue(key, getValue()));
  configWrite = run.catch(() => {});
  return run;
}

async function saveToggle(input, key) {
  const enabled = input.checked;
  const unmount = key === "exclude_unmount";
  // Unmounting applies to the excluded apps: the running ones need a restart, unless reverted.
  const excludedRunning = () => userApps.filter((app) => app.appId !== null && excludedApps.has(app.pkg) && !isLocked(app));
  if (unmount) excludedRunning().forEach((app) => ensureAppBaseline(app.appId, app.pkg));
  input.disabled = true;
  const result = await queueConfigWrite(key, () => (enabled ? "1" : "0"));
  input.disabled = false;

  if (result.code !== 0) {
    input.checked = !enabled;
    showToast("save_failed", true);
    return;
  }
  if (unmount) {
    savedExcludeUnmount = enabled;
    const tick = applyRunningProcsOutput(procSection(result));
    const apps = excludedRunning();
    apps.forEach((app) => updatePendingForAppId(app.appId, true, enabled, tick));
    savePendingStorage();
    syncProcPoll();
    syncAppRows(apps.map((app) => app.pkg));
  }
  showToast("saved");
}

// ---------------------------------------------------------------------------
// App exclusion

function appsCommand() {
  return [
    'pm list packages -3 2>/dev/null',
    'echo "---UIDS---"',
    `cut -d' ' -f1,2 ${PACKAGES_LIST_PATH} 2>/dev/null`,
    'echo "---PROCS---"',
    runningProcsCommand(),
  ].join("\n");
}

// The current kernel starttime tick (of a fresh child, so after any write before it), the boot
// time, and every running user-app process as app_id:starttime, all in one clock-tick domain.
function runningProcsCommand() {
  return [
    'sh -c \'read -r _s < /proc/self/stat 2>/dev/null || exit 0; case "$_s" in *") "*) _s=${_s##*) }; set -- $_s; echo "tick=${20}";; esac\'',
    'while read -r _k _v _; do [ "$_k" = "btime" ] && { echo "btime=$_v"; break; }; done < /proc/stat 2>/dev/null',
    'for _e in $(stat -c "%u:%n" /proc/[0-9]* 2>/dev/null || true); do',
    '  _u=${_e%%:*}; case "$_u" in ""|*[!0-9]*) continue;; esac; _a=$((_u % 100000))',
    '  if [ "$_a" -ge 10000 ] && [ "$_a" -le 19999 ] && read -r _s < "${_e#*:}/stat" 2>/dev/null; then',
    '    case "$_s" in *") "*) _s=${_s##*) }; set -- $_s; echo "proc=$_a:${20}";; esac',
    '  fi',
    'done',
    'true',
  ].join("\n");
}

const procSection = (result) => String((result && result.stdout) || "").split("---PROCS---")[1] || "";

function loadPendingStorage() {
  try {
    const saved = JSON.parse(localStorage.getItem(PENDING_STORAGE_KEY) || "null");
    if (!saved || saved.btime !== bootId || !Array.isArray(saved.entries)) {
      localStorage.removeItem(PENDING_STORAGE_KEY);
      return;
    }
    saved.entries.forEach(([id, tick]) => {
      id = Number(id); tick = Number(tick);
      if (Number.isFinite(id) && Number.isFinite(tick) && !(pendingSince.get(id) >= tick)) pendingSince.set(id, tick);
    });
  } catch (_) {}
}

function savePendingStorage() {
  if (!bootId) return;
  try {
    const entries = [...pendingSince.entries()].filter(([, tick]) => Number.isFinite(tick));
    if (entries.length) localStorage.setItem(PENDING_STORAGE_KEY, JSON.stringify({ btime: bootId, entries }));
    else localStorage.removeItem(PENDING_STORAGE_KEY);
  } catch (_) {}
}

// What a running app started with, recorded before the first change in this session, so a
// change undone before a restart clears the badge again.
function ensureAppBaseline(appId, pkg) {
  if (appId === null || !runningOldest.has(appId)) {
    baselineById.delete(appId);
  } else if (!baselineById.has(appId) && !pendingSince.has(appId)) {
    baselineById.set(appId, { maxTick: runningNewest.get(appId), excluded: savedExcluded.has(pkg), unmount: savedExcludeUnmount });
  }
}

function updatePendingForAppId(appId, excluded, unmount, writeTick) {
  if (appId === null || !runningOldest.has(appId)) {
    pendingSince.delete(appId);
    baselineById.delete(appId);
    return;
  }
  const base = baselineById.get(appId);
  if (base && runningNewest.get(appId) <= base.maxTick && base.excluded === excluded && (!excluded || base.unmount === unmount)) {
    pendingSince.delete(appId);   // back to exactly what the running process started with
    return;
  }
  const tick = Number.isFinite(writeTick) ? writeTick : Infinity;
  if (runningOldest.get(appId) <= tick) pendingSince.set(appId, tick);
  else pendingSince.delete(appId);
}

// Reads runningProcsCommand() output into the running maps and drops the apps restarted or
// stopped since their change. Returns the write's tick (null without /proc data).
function applyRunningProcsOutput(text) {
  let tick = null, btime = "";
  const oldest = new Map(), newest = new Map();
  String(text || "").split(/\r?\n/).forEach((raw) => {
    const line = raw.trim();
    if (line.startsWith("tick=")) {
      if (Number.isFinite(Number(line.slice(5)))) tick = Number(line.slice(5));
    } else if (line.startsWith("btime=")) {
      btime = line.slice(6).trim();
    } else if (line.startsWith("proc=")) {
      const [id, start] = line.slice(5).split(":").map(Number);
      if (Number.isFinite(id) && Number.isFinite(start)) {
        if (!(oldest.get(id) <= start)) oldest.set(id, start);
        if (!(newest.get(id) >= start)) newest.set(id, start);
      }
    }
  });
  if (tick === null && !btime) return null;
  procsKnown = true;
  if (btime && btime !== bootId) {
    if (bootId) { pendingSince.clear(); baselineById.clear(); }
    bootId = btime;
    loadPendingStorage();
  }
  runningOldest = oldest;
  runningNewest = newest;
  let changed = false;
  for (const [id, since] of [...pendingSince]) {
    if (!oldest.has(id) || (Number.isFinite(since) && oldest.get(id) > since)) {
      pendingSince.delete(id);
      baselineById.delete(id);
      changed = true;
    }
  }
  for (const [id, base] of [...baselineById]) {
    if (!oldest.has(id) || oldest.get(id) > base.maxTick) baselineById.delete(id);
  }
  if (changed) savePendingStorage();
  syncProcPoll();
  return tick;
}

async function refreshRunningProcs() {
  const exec = getExec();
  if (procsRefreshing || !exec || !procsKnown) return;
  procsRefreshing = true;
  try {
    const before = [...pendingSince.keys()];
    const result = await exec(runningProcsCommand());
    if (result && result.stdout) {
      applyRunningProcsOutput(result.stdout);
      const gone = before.filter((id) => !pendingSince.has(id)).flatMap((id) => appIdGroups.get(id) || []);
      if (gone.length) syncAppRows(gone);
    }
  } catch (_) {
  } finally {
    procsRefreshing = false;
  }
}

// While a badge shows on the open Apps page, /proc is read again every 2.5 s (a timeout chain).
function syncProcPoll() {
  const want = procsKnown && currentTab === "apps" && !document.hidden && appsState === "ready" && pendingSince.size > 0;
  if (want && !procPollTimer) {
    procPollTimer = setTimeout(() => { procPollTimer = null; refreshRunningProcs().finally(syncProcPoll); }, 2500);
  } else if (!want && procPollTimer) {
    clearTimeout(procPollTimer);
    procPollTimer = null;
  }
}

// Uses the KernelSU WebUI package API for display names when the manager provides it.
function loadAppLabels(packages) {
  const bridge = window.ksu;
  if (!bridge || typeof bridge.getPackagesInfo !== "function" || !packages.length) {
    return {};
  }
  try {
    const info = JSON.parse(bridge.getPackagesInfo(JSON.stringify(packages)));
    const labels = {};
    (Array.isArray(info) ? info : []).forEach((item) => {
      if (item && item.packageName && item.appLabel) {
        labels[item.packageName] = String(item.appLabel);
      }
    });
    return labels;
  } catch (_) {
    return {};
  }
}

async function loadApps() {
  const exec = getExec();
  if (!exec) {
    return;
  }

  const result = await exec(appsCommand());
  if (result.code !== 0 && !result.stdout) {
    appsState = "failed";
    renderApps();
    showToast("apps_failed", true);
    return;
  }

  const [pmPart, restPart = ""] = result.stdout.split("---UIDS---");
  const [uidPart = "", procPart = ""] = restPart.split("---PROCS---");
  const packages = pmPart
    .split(/\r?\n/)
    .map((line) => line.trim().replace(/^package:/, ""))
    .filter((pkg) => PACKAGE_RE.test(pkg));

  // Mirror the daemon: packages sharing an app id are excluded together or not at all.
  const appIdOf = new Map();
  appIdGroups = new Map();
  uidPart.split(/\r?\n/).forEach((line) => {
    const [pkg, uid] = line.trim().split(/\s+/);
    const appId = Number(uid) % 100000;
    if (!pkg || !Number.isFinite(appId)) {
      return;
    }
    appIdOf.set(pkg, appId);
    if (appId >= 10000 && appId <= 19999) {
      if (!appIdGroups.has(appId)) {
        appIdGroups.set(appId, []);
      }
      appIdGroups.get(appId).push(pkg);
    }
  });
  userPackages = new Set(packages);

  const labels = loadAppLabels(packages);
  userApps = packages.map((pkg) => ({
    pkg,
    label: labels[pkg] || "",
    appId: appIdOf.has(pkg) ? appIdOf.get(pkg) : null,
  }));
  appsState = "ready";
  applyRunningProcsOutput(procPart);
  renderApps();
}

function groupOf(app) {
  const group = app.appId !== null ? appIdGroups.get(app.appId) : null;
  return group && group.length ? group : [app.pkg];
}

// An app whose UID is shared with a system package cannot be excluded: the daemon excludes
// a UID only when every package on it is listed, and system packages must never be listed.
function isLocked(app) {
  return groupOf(app).some((pkg) => !userPackages.has(pkg));
}

function excludedUserCount() {
  if (appsState !== "ready") {
    return excludedApps.size;
  }
  return userApps.filter((app) => excludedApps.has(app.pkg) && !isLocked(app)).length;
}

function isPending(pkg) {
  if (!procsKnown) return Boolean(initialExcluded) && excludedApps.has(pkg) !== initialExcluded.has(pkg);
  const app = userApps.find((item) => item.pkg === pkg);
  const id = app ? app.appId : null;
  return id !== null && pendingSince.has(id) && runningOldest.get(id) <= pendingSince.get(id);
}

function renderAppCounts() {
  const excluded = excludedUserCount();
  $("v-excluded-count").textContent = excluded || "";
  const filterButtons = $("app-filter").querySelectorAll("button");
  filterButtons[0].textContent = `${t("filter_all")} ${appsState === "ready" ? userApps.length : ""}`.trim();
  filterButtons[1].textContent = `${t("filter_excluded")} ${excluded}`;
  filterButtons.forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.filter === appFilter));
  });
}

function renderApps() {
  const list = $("app-list");
  renderAppCounts();

  if (appsState !== "ready" || !configLoaded) {
    const key = appsState === "failed" ? "apps_failed" : "apps_loading";
    list.innerHTML = `<p class="empty">${escapeHtml(t(key))}</p>`;
    return;
  }

  const query = $("app-search").value.trim().toLowerCase();
  const apps = userApps
    .filter((app) => appFilter === "all" || (excludedApps.has(app.pkg) && !isLocked(app)))
    .filter((app) => !query || app.pkg.toLowerCase().includes(query) || app.label.toLowerCase().includes(query))
    .sort((a, b) => (excludedApps.has(b.pkg) - excludedApps.has(a.pkg))
      || (a.label || a.pkg).localeCompare(b.label || b.pkg));

  if (!apps.length) {
    const key = userApps.length ? "apps_no_match" : "apps_none";
    list.innerHTML = `<p class="empty">${escapeHtml(t(key))}</p>`;
    return;
  }

  list.innerHTML = apps.map((app) => {
    const title = app.label || app.pkg;
    // Without a label the last package segment gives the letter: "com.x.telegram" -> "T", not "C".
    const initial = ((app.label || app.pkg.split(".").pop()).replace(/^[^A-Za-z0-9\p{L}]+/u, "").charAt(0) || "?").toUpperCase();
    const shared = groupOf(app).length - 1;
    const locked = isLocked(app);
    let note = "";
    if (locked) {
      note = t("shared_uid_system");
    } else if (shared > 0) {
      note = t("shared_uid", { n: shared });
    }
    return `
      <label class="toggle-row app-row">
        <input type="checkbox" role="switch" data-pkg="${escapeHtml(app.pkg)}"${excludedApps.has(app.pkg) && !locked ? " checked" : ""}${locked ? " disabled" : ""}>
        <span class="avatar" aria-hidden="true">${escapeHtml(initial)}</span>
        <span class="app-text">
          <span class="app-title">
            <span class="app-label">${escapeHtml(title)}</span>
            <span class="badge badge-warn" data-pending-for="${escapeHtml(app.pkg)}"${isPending(app.pkg) ? "" : " hidden"}>${escapeHtml(t("pending_restart"))}</span>
          </span>
          ${app.label ? `<span class="app-pkg">${escapeHtml(app.pkg)}</span>` : ""}
          ${note ? `<span class="app-note">${escapeHtml(note)}</span>` : ""}
        </span>
        <span class="switch" aria-hidden="true"></span>
      </label>
    `;
  }).join("");
}

// Updates rows in place instead of re-rendering, so a toggled row does not jump away
// from under the user's finger when the list re-sorts.
function syncAppRows(packages) {
  packages.forEach((pkg) => {
    const input = $("app-list").querySelector(`input[data-pkg="${CSS.escape(pkg)}"]`);
    if (input) {
      input.checked = excludedApps.has(pkg);
    }
    const badge = $("app-list").querySelector(`[data-pending-for="${CSS.escape(pkg)}"]`);
    if (badge) {
      badge.hidden = !isPending(pkg);
    }
  });
  renderAppCounts();
}

async function toggleApp(pkg, excluded) {
  const app = userApps.find((item) => item.pkg === pkg) || { pkg, appId: null };
  if (isLocked(app) || !configLoaded) {
    return;
  }
  ensureAppBaseline(app.appId, pkg);
  const group = groupOf(app);
  group.forEach((member) => {
    if (excluded) {
      excludedApps.add(member);
    } else {
      excludedApps.delete(member);
    }
  });
  updatePendingForAppId(app.appId, excluded, savedExcludeUnmount, Infinity);
  syncAppRows(group);

  // Drop packages that are no longer installed so the list never holds invisible entries.
  let written = "";
  const result = await queueConfigWrite("exclude_apps", () => {
    written = [...excludedApps]
      .filter((p) => userPackages.has(p) && PACKAGE_RE.test(p))
      .sort()
      .join(",");
    return written;
  });

  if (result.code !== 0) {
    excludedApps = new Set(savedExcluded);
    updatePendingForAppId(app.appId, savedExcluded.has(pkg), savedExcludeUnmount, null);
    renderApps();
    showToast("save_failed", true);
    return;
  }
  savedExcluded = new Set(written ? written.split(",") : []);
  updatePendingForAppId(app.appId, savedExcluded.has(pkg), savedExcludeUnmount, applyRunningProcsOutput(procSection(result)));
  savePendingStorage();
  syncProcPoll();
  syncAppRows(group);
  showToast("saved");
}
