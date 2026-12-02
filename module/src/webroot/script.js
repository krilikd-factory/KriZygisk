// The work directory keeps its inherited name: it is the storage/protocol namespace shared with
// the daemon, the injector and the monitor (see UPSTREAM.md), not branding.
const PROP_PATH = "/data/system_de/nyazygisk/module.prop";
const CONFIG_PATH = "/data/system_de/nyazygisk/config.prop";
const CONFIG_DIR = "/data/system_de/nyazygisk";
const PACKAGES_LIST_PATH = "/data/system/packages.list";
const WATCH_STATUS_PATH = `${CONFIG_DIR}/watcher.status`;
// Written by zygiskd at start: who unmounts module traces for apps (kernel with SUSFS, or KriZygisk).
const KH_STATUS_PATH = `${CONFIG_DIR}/kernel_hiding.status`;
// The module directory follows the family id (zygisksu), which KriZygisk keeps.
const MODULE_DIR = "/data/adb/modules/zygisksu";
// AutoSystemBoost, read only: its module.prop version and the presence of its own marker files.
const ASB_MODULE_DIR = "/data/adb/modules/AutoSystemBoost";
const MODULE_MARKER = "@@NZMOD@@ ";
const LANG_STORAGE_KEY = "krizygisk.lang";
const THEME_STORAGE_KEY = "krizygisk.theme";
const THEMES = ["dark", "light", "glass"];
// Read once as a fallback so a language picked before the fork (same WebUI) survives the switch.
const LEGACY_LANG_STORAGE_KEY = "nyazygisk.lang";
const GOOD_STATUSES = new Set(["running", "injected", "tracing", "detached"]);
const BAD_STATUSES = new Set(["stopped", "exited", "crashed", "not_injected"]);
const PACKAGE_RE = /^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)+$/;

const I18N = {
  ru: {
    language: "Язык",
    tabs: "Разделы",
    tab_overview: "Обзор",
    tab_apps: "Приложения",
    info: "Устройство и окружение",
    modules: "Активные модули",
    settings: "Настройки",
    monitor: "Монитор",
    zygote: "Zygote",
    daemon: "Демон",
    root: "Root",
    rom: "Система",
    asb_module: "Модуль ASB",
    asb_absent: "Не установлен",
    asb_enabled: "Включён",
    asb_disabled: "Выключен",
    asb_remove: "Будет удалён после перезагрузки",
    asb_zy_present: "Zygisk-часть ASB установлена; статус связи — в самом ASB",
    asb_zy_parked: "Zygisk-часть ASB отложена (zygisk.off)",
    asb_zy_absent: "Zygisk-часть ASB не установлена",
    asb_hint_absent: "AutoSystemBoost — модуль оптимизации; KriZygisk служит для него провайдером Zygisk",
    kernel: "Ядро",
    crash_protection: "Защита от падений",
    crash_protection_hint: "Модуль, уронивший Zygote или system_server, отключается до перезагрузки",
    denylist_mode: "Приложения из DenyList",
    denylist_mode_0: "Не трогать",
    denylist_mode_1: "Без модулей",
    denylist_mode_2: "С модулями",
    denylist_hint_0: "KriZygisk не размонтирует их и загружает модули",
    denylist_hint_1: "Размонтировать и не загружать модули",
    denylist_hint_2: "Размонтировать и загружать модули",
    dmesg_log: "Логи в dmesg",
    dmesg_log_hint: "Важные события дублируются в журнал ядра и переживают сбой",
    ms_loaded: "Загружен",
    ms_dlopen_failed: "Не загрузился",
    ms_no_entry: "Нет точки входа",
    ms_rejected: "Отклонён",
    ms_suspended: "Отключён до перезагрузки",
    suspended_banner: "{names}: уронил Zygote или system_server, отключён до перезагрузки",
    diagnostics: "Диагностика",
    report_hint: "Отчёт сохраняется в «Загрузки» только по нажатию: статус, журнал KriZygisk и сбои Zygote и system_server прошлой загрузки. Список исключений в него не попадает.",
    report_button: "Собрать отчёт",
    report_saved: "Отчёт сохранён в «Загрузки»",
    report_failed: "Не удалось собрать отчёт",
    hiding: "Скрытие",
    hiding_kernel: "Ядро",
    hiding_sub_kernel: "Размонтирует ядро, KriZygisk не дублирует",
    hiding_sub_own: "Размонтирует KriZygisk",
    mem: "Память KriZygisk: {m} МБ",
    mem_parts: "монитор {a} · демон {b}",
    mem_comp: "компаньоны {c}",
    sdk: "SDK",
    abi: "ABI",
    running: "Работает",
    tracing: "Отслеживается",
    exec_gate: "Шлюз exec",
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
    status_warn_hint: "Часть компонентов не работает; модули могут не загрузиться",
    status_down: "Не работает",
    status_down_hint: "Zygisk не активен. Попробуйте перезагрузить устройство",
    status_unknown: "Состояние неизвестно",
    status_unknown_hint: "Не удалось прочитать текущее состояние",
    reload: "Обновить",
    theme: "Тема",
    theme_dark: "Тёмная",
    theme_light: "Светлая",
    theme_glass: "Liquid Glass",
    modules_none: "Нет активных модулей Zygisk",
    target: "Цель",
    by_author: "Автор:",
    reloaded: "Обновлено",
    safe_title: "Безопасный режим",
    safe_hint: "Zygisk выключен: {n} загрузки подряд не завершились. Отчёт сохранит их следы.",
    safe_retry: "Попробовать снова",
    apply_hint: "Обновление установлено, работает прежняя версия. Применить без перезагрузки: быстрый перезапуск Android (≈20 с, ядро не перезагружается).",
    apply_hint_reboot: "Обновление установлено, работает прежняя версия. Перезагрузите устройство, чтобы применить.",
    apply_now: "Применить",
    apply_confirm: "Нажмите ещё раз",
    apply_started: "Перезапуск Android…",
    safe_cleared: "После перезагрузки KriZygisk запустится снова",
    saved: "Сохранено",
    load_failed: "Не удалось прочитать состояние модуля",
    save_failed: "Не удалось сохранить настройку",
    bridge_missing: "Не найден поддерживаемый мост WebUI",
    anonymous_memory: "Анонимная память",
    anonymous_memory_hint: "Скрывать отображения модулей после специализации. Больше памяти: каждое приложение держит свою копию кода модулей",
    custom_linker: "Собственный компоновщик",
    custom_linker_hint: "Загружать модули без системного компоновщика (экспериментально). Библиотека KriZygisk тогда остаётся в приложениях",
    detach_init: "Снимать трассировку после загрузки",
    detach_init_hint: "Без шлюза ядра: после загрузки перестать трассировать процесс инициализации, следить за Zygote и вернуть трассировку при его перезапуске. Со следующей загрузки",
    plt_engine: "Движок PLT-хуков",
    plt_engine_hint: "Реализация хуков для модулей ZN",
    app_exclude: "Исключение приложений",
    app_exclude_hint: "Отмеченные пользовательские приложения не загружают модули Zygisk. Системные приложения исключить нельзя. Изменения вступают в силу при следующем запуске приложения.",
    exclude_unmount: "Отключать монтирования для исключённых",
    exclude_unmount_hint: "Также скрывать монтирования модулей, как DenyList",
    search_apps: "Поиск по названию или пакету",
    user_apps: "Пользовательские приложения",
    filter_all: "Все",
    filter_excluded: "Исключённые",
    apps_loading: "Загрузка приложений…",
    apps_failed: "Не удалось получить список приложений",
    apps_none: "Нет пользовательских приложений",
    apps_no_match: "Нет подходящих приложений",
    pending_restart: "Перезапустите приложение",
    shared_uid: "Использует общий UID ещё с {n} пакетами; они переключаются вместе",
    shared_uid_system: "Использует общий UID с системным пакетом, исключить нельзя",
    companion: "Компаньон",
    watch_title: "Наблюдение за config.prop",
    watch_mode: "Режим",
    watch_state: "Наблюдение",
    watch_last: "Последнее перечитывание",
    watch_reloads: "Перечитываний",
    watch_events: "События",
    watch_reloads_fmt: "всего {t} · применено {s} · без изменений {u} · ошибок {e}",
    watch_events_fmt: "объединено {c} · переполнений {o} · перерегистраций {r}",
    watch_hint: "Обновляется при открытии страницы и по кнопке «Обновить»; в фоне ничего не работает.",
    wm_inotify: "События (inotify)",
    wm_degraded: "Без наблюдателя: чтение при каждом запросе",
    wm_error: "Наблюдатель остановлен из-за ошибки: чтение при каждом запросе",
    wm_starting: "Запускается",
    wm_stopped: "Остановлен",
    wm_missing: "Статуса пока нет (демон его ещё не записал)",
    ws_active: "Каталог отслеживается",
    ws_ancestor: "Ожидание появления каталога",
    ws_lost: "Не отслеживается",
    wr_initial: "Первая загрузка",
    wr_applied: "Применено",
    wr_unchanged: "Без изменений",
    wr_error: "Отклонено: действует последний корректный список",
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
  },
  en: {
    language: "Language",
    tabs: "Tabs",
    tab_overview: "Overview",
    tab_apps: "Apps",
    info: "Device & environment",
    modules: "Active modules",
    settings: "Settings",
    monitor: "Monitor",
    zygote: "Zygote",
    daemon: "Daemon",
    root: "Root",
    rom: "System",
    asb_module: "ASB module",
    asb_absent: "Not installed",
    asb_enabled: "Enabled",
    asb_disabled: "Disabled",
    asb_remove: "Will be removed after reboot",
    asb_zy_present: "ASB's Zygisk part is installed; its link status is shown in ASB",
    asb_zy_parked: "ASB's Zygisk part is parked (zygisk.off)",
    asb_zy_absent: "ASB's Zygisk part is not installed",
    asb_hint_absent: "AutoSystemBoost is a tuning module; KriZygisk is its Zygisk provider",
    kernel: "Kernel",
    crash_protection: "Crash protection",
    crash_protection_hint: "A module that crashes Zygote or system_server is turned off until reboot",
    denylist_mode: "DenyList apps",
    denylist_mode_0: "Ignore",
    denylist_mode_1: "No modules",
    denylist_mode_2: "With modules",
    denylist_hint_0: "KriZygisk does not unmount them and loads modules",
    denylist_hint_1: "Unmount and load no modules",
    denylist_hint_2: "Unmount and load modules",
    dmesg_log: "Log to dmesg",
    dmesg_log_hint: "Key events are copied to the kernel log and survive a crash",
    ms_loaded: "Loaded",
    ms_dlopen_failed: "Failed to load",
    ms_no_entry: "No entry point",
    ms_rejected: "Rejected",
    ms_suspended: "Off until reboot",
    suspended_banner: "{names}: crashed Zygote or system_server, off until reboot",
    diagnostics: "Diagnostics",
    report_hint: "The report is saved to Downloads only when you tap: status, the KriZygisk log and the previous boot's Zygote and system_server crashes. The exclusion list is not included.",
    report_button: "Create report",
    report_saved: "Report saved to Downloads",
    report_failed: "Could not create the report",
    hiding: "Hiding",
    hiding_kernel: "Kernel",
    hiding_sub_kernel: "The kernel unmounts; KriZygisk does not repeat it",
    hiding_sub_own: "KriZygisk unmounts",
    mem: "KriZygisk memory: {m} MB",
    mem_parts: "monitor {a} · daemon {b}",
    mem_comp: "companions {c}",
    sdk: "SDK",
    abi: "ABI",
    running: "Running",
    tracing: "Tracing",
    exec_gate: "Exec gate",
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
    status_down_hint: "Zygisk is not active. Try rebooting the device",
    status_unknown: "Status unknown",
    status_unknown_hint: "The current status could not be read",
    reload: "Reload",
    theme: "Theme",
    theme_dark: "Dark",
    theme_light: "Light",
    theme_glass: "Liquid Glass",
    modules_none: "No active Zygisk modules",
    target: "Target",
    by_author: "by",
    reloaded: "Reloaded",
    safe_title: "Safe mode",
    safe_hint: "Zygisk is off: {n} boots in a row did not complete. A report keeps their evidence.",
    safe_retry: "Try again",
    apply_hint: "Update installed; the previous version is still running. Apply without a reboot: a quick Android restart (~20 s, the kernel does not reboot).",
    apply_hint_reboot: "Update installed; the previous version is still running. Reboot to apply it.",
    apply_now: "Apply",
    apply_confirm: "Tap again to confirm",
    apply_started: "Restarting Android…",
    safe_cleared: "KriZygisk starts again after a reboot",
    saved: "Saved",
    load_failed: "Failed to read module status",
    save_failed: "Failed to save setting",
    bridge_missing: "No supported WebUI bridge detected",
    anonymous_memory: "Anonymous memory",
    anonymous_memory_hint: "Hide module mappings after specialization. Costs memory: every app keeps its own copy of the modules' code",
    custom_linker: "Custom linker",
    custom_linker_hint: "Load modules without the system linker (experimental). KriZygisk's library then stays loaded in apps",
    detach_init: "Release init after boot",
    detach_init_hint: "Without the exec gate: stop tracing init (PID 1) after boot, watch Zygote and trace init again if it restarts. From the next boot",
    plt_engine: "PLT hook engine",
    plt_engine_hint: "Hook implementation for ZN modules",
    app_exclude: "App exclusion",
    app_exclude_hint: "Checked user apps load no Zygisk modules. System apps cannot be excluded. Changes take effect the next time the app starts.",
    exclude_unmount: "Unmount for excluded apps",
    exclude_unmount_hint: "Also hide module mounts, like the DenyList",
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
    watch_state: "Watch",
    watch_last: "Last reload",
    watch_reloads: "Reloads",
    watch_events: "Events",
    watch_reloads_fmt: "{t} total · {s} applied · {u} unchanged · {e} errors",
    watch_events_fmt: "{c} merged · {o} overflows · {r} re-watches",
    watch_hint: "Updated when the page opens and when you tap Reload; nothing runs in the background.",
    wm_inotify: "Events (inotify)",
    wm_degraded: "No watcher: read on every request",
    wm_error: "Watcher stopped after an error: read on every request",
    wm_starting: "Starting",
    wm_stopped: "Stopped",
    wm_missing: "No status yet (the daemon has not written it)",
    ws_active: "Directory watched",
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
  },
  ar: {
    language: "اللغة",
    tabs: "علامات التبويب",
    tab_overview: "نظرة عامة",
    tab_apps: "التطبيقات",
    info: "الجهاز والبيئة",
    modules: "الوحدات النشطة",
    settings: "الإعدادات",
    monitor: "المراقب",
    zygote: "Zygote",
    daemon: "الخدمة الخلفية",
    root: "Root",
    rom: "النظام",
    asb_module: "وحدة ASB",
    asb_absent: "غير مثبتة",
    asb_enabled: "مفعّلة",
    asb_disabled: "معطّلة",
    asb_remove: "ستُزال بعد إعادة التشغيل",
    asb_zy_present: "جزء Zygisk من ASB مثبت؛ حالة الاتصال معروضة في ASB نفسه",
    asb_zy_parked: "جزء Zygisk من ASB موقوف (zygisk.off)",
    asb_zy_absent: "جزء Zygisk من ASB غير مثبت",
    asb_hint_absent: "AutoSystemBoost وحدة لتحسين الأداء؛ وKriZygisk هو مزوّد Zygisk لها",
    kernel: "النواة",
    crash_protection: "الحماية من الأعطال",
    crash_protection_hint: "تُعطَّل الوحدة التي توقِف Zygote أو system_server حتى إعادة التشغيل",
    denylist_mode: "تطبيقات DenyList",
    denylist_mode_0: "تجاهل",
    denylist_mode_1: "بلا وحدات",
    denylist_mode_2: "مع الوحدات",
    denylist_hint_0: "لا يُلغي KriZygisk تحميلها ويحمّل الوحدات",
    denylist_hint_1: "إلغاء التحميل وعدم تحميل الوحدات",
    denylist_hint_2: "إلغاء التحميل وتحميل الوحدات",
    dmesg_log: "السجل إلى dmesg",
    dmesg_log_hint: "تُنسخ الأحداث المهمة إلى سجل النواة وتبقى بعد العطل",
    ms_loaded: "محمّلة",
    ms_dlopen_failed: "فشل التحميل",
    ms_no_entry: "لا نقطة دخول",
    ms_rejected: "مرفوضة",
    ms_suspended: "معطّلة حتى إعادة التشغيل",
    suspended_banner: "{names}: أوقف Zygote أو system_server، معطّلة حتى إعادة التشغيل",
    diagnostics: "التشخيص",
    report_hint: "يُحفَظ التقرير في التنزيلات عند الضغط فقط: الحالة وسجل KriZygisk وأعطال Zygote وsystem_server في التشغيل السابق. لا تُضمَّن قائمة الاستثناء.",
    report_button: "إنشاء تقرير",
    report_saved: "حُفِظ التقرير في التنزيلات",
    report_failed: "تعذّر إنشاء التقرير",
    hiding: "الإخفاء",
    hiding_kernel: "النواة",
    hiding_sub_kernel: "النواة تُلغي التحميل ولا يكرّره KriZygisk",
    hiding_sub_own: "يُلغي KriZygisk التحميل",
    mem: "ذاكرة KriZygisk: {m} ميغابايت",
    mem_parts: "المراقب {a} · الخادم {b}",
    mem_comp: "المرافقات {c}",
    sdk: "SDK",
    abi: "ABI",
    running: "يعمل",
    tracing: "قيد التتبع",
    exec_gate: "بوابة exec",
    detached: "تم تحرير init",
    stopped: "متوقف",
    exited: "انتهى",
    injected: "تم الحقن",
    not_injected: "لم يتم الحقن",
    crashed: "تعطّل",
    unknown: "غير معروف",
    status_ok: "كل شيء يعمل",
    status_ok_hint: "تم حقن جميع المكوّنات وهي تعمل",
    status_warn: "يعمل جزئيًا",
    status_warn_hint: "بعض المكوّنات لا تعمل؛ قد لا تُحمَّل الوحدات",
    status_down: "لا يعمل",
    status_down_hint: "Zygisk غير نشط. جرّب إعادة تشغيل الجهاز",
    status_unknown: "الحالة غير معروفة",
    status_unknown_hint: "تعذّرت قراءة الحالة الحالية",
    reload: "تحديث",
    theme: "السمة",
    theme_dark: "داكنة",
    theme_light: "فاتحة",
    theme_glass: "Liquid Glass",
    modules_none: "لا توجد وحدات Zygisk نشطة",
    target: "الهدف",
    by_author: "بواسطة",
    reloaded: "تم التحديث",
    safe_title: "الوضع الآمن",
    safe_hint: "Zygisk متوقف: لم تكتمل {n} عمليات إقلاع متتالية. يحتفظ التقرير بآثارها.",
    safe_retry: "حاول مرة أخرى",
    apply_hint: "تم تثبيت التحديث، والإصدار السابق ما زال يعمل. طبّقه دون إعادة تشغيل: إعادة تشغيل سريعة لأندرويد (≈20 ث، دون إعادة تشغيل النواة).",
    apply_hint_reboot: "تم تثبيت التحديث، والإصدار السابق ما زال يعمل. أعد تشغيل الجهاز لتطبيقه.",
    apply_now: "تطبيق",
    apply_confirm: "اضغط مرة أخرى للتأكيد",
    apply_started: "جارٍ إعادة تشغيل أندرويد…",
    safe_cleared: "سيعمل KriZygisk مجددًا بعد إعادة التشغيل",
    saved: "تم الحفظ",
    load_failed: "تعذّرت قراءة حالة الوحدة",
    save_failed: "تعذّر حفظ الإعداد",
    bridge_missing: "لم يُعثر على جسر WebUI مدعوم",
    anonymous_memory: "ذاكرة مجهولة",
    anonymous_memory_hint: "إخفاء تعيينات الوحدات بعد التخصيص. يستهلك ذاكرة أكثر: يحتفظ كل تطبيق بنسخته الخاصة من شيفرة الوحدات",
    custom_linker: "رابط مخصّص",
    custom_linker_hint: "تحميل الوحدات دون رابط النظام (تجريبي). تبقى مكتبة KriZygisk عندها محمّلة في التطبيقات",
    detach_init: "تحرير init بعد الإقلاع",
    detach_init_hint: "بدون بوابة exec: إيقاف تتبع init ‏(PID 1) بعد الإقلاع ومراقبة Zygote وإعادة التتبع إذا أُعيد تشغيله. من الإقلاع التالي",
    plt_engine: "محرك خطافات PLT",
    plt_engine_hint: "طريقة تنفيذ الخطافات لوحدات ZN",
    app_exclude: "استثناء التطبيقات",
    app_exclude_hint: "تطبيقات المستخدم المحددة لا تحمّل وحدات Zygisk. لا يمكن استثناء تطبيقات النظام. تسري التغييرات عند تشغيل التطبيق في المرة القادمة.",
    exclude_unmount: "إلغاء التركيب للتطبيقات المستثناة",
    exclude_unmount_hint: "إخفاء تركيبات الوحدات أيضًا، مثل DenyList",
    search_apps: "ابحث بالاسم أو الحزمة",
    user_apps: "تطبيقات المستخدم",
    filter_all: "الكل",
    filter_excluded: "المستثناة",
    apps_loading: "جارٍ تحميل التطبيقات…",
    apps_failed: "تعذّر سرد التطبيقات",
    apps_none: "لا توجد تطبيقات مستخدم",
    apps_no_match: "لا توجد تطبيقات مطابقة",
    pending_restart: "أعد تشغيل التطبيق",
    shared_uid: "يتشارك UID مع {n} حزمة أخرى؛ تُبدَّل معًا",
    shared_uid_system: "يتشارك UID مع حزمة نظام ولا يمكن استثناؤه",
    companion: "رفيق",
    watch_title: "مراقبة config.prop",
    watch_mode: "الوضع",
    watch_state: "المراقبة",
    watch_last: "آخر إعادة قراءة",
    watch_reloads: "إعادات القراءة",
    watch_events: "الأحداث",
    watch_reloads_fmt: "{t} إجمالًا · {s} مطبّقة · {u} دون تغيير · {e} أخطاء",
    watch_events_fmt: "{c} مدمجة · {o} تجاوزات · {r} إعادات مراقبة",
    watch_hint: "يُحدَّث عند فتح الصفحة وعند الضغط على «تحديث»؛ لا شيء يعمل في الخلفية.",
    wm_inotify: "أحداث (inotify)",
    wm_degraded: "دون مراقب: قراءة عند كل طلب",
    wm_error: "توقّف المراقب بعد خطأ: قراءة عند كل طلب",
    wm_starting: "جارٍ البدء",
    wm_stopped: "متوقف",
    wm_missing: "لا توجد حالة بعد (لم تكتبها الخدمة الخلفية)",
    ws_active: "المجلد قيد المراقبة",
    ws_ancestor: "بانتظار ظهور المجلد",
    ws_lost: "غير مراقَب",
    wr_initial: "التحميل الأول",
    wr_applied: "تم التطبيق",
    wr_unchanged: "دون تغيير",
    wr_error: "مرفوض: تبقى آخر قائمة سليمة",
    wr_none: "ليس بعد",
    we_io: "خطأ في القراءة",
    we_permission: "لا توجد صلاحية",
    we_too_large: "الملف كبير جدًا",
    we_not_utf8: "ليس UTF-8",
    we_nul: "بايت NUL في الملف",
    we_malformed: "سطر تالف",
    we_bad_package: "اسم حزمة غير صالح",
    we_bad_value: "قيمة غير صالحة",
    we_packages_list: "تعذّرت قراءة packages.list",
    we_inotify_init: "inotify غير متاح",
    we_watch_add: "تعذّرت إضافة المراقبة",
    we_poll: "فشل انتظار الأحداث",
    we_read: "فشلت قراءة الأحداث",
  },
  zh: {
    language: "语言",
    tabs: "标签页",
    tab_overview: "概览",
    tab_apps: "应用",
    info: "设备与环境",
    modules: "已启用模块",
    settings: "设置",
    monitor: "监控",
    zygote: "Zygote",
    daemon: "守护进程",
    root: "Root 方案",
    rom: "系统",
    asb_module: "ASB 模块",
    asb_absent: "未安装",
    asb_enabled: "已启用",
    asb_disabled: "已停用",
    asb_remove: "重启后将移除",
    asb_zy_present: "已安装 ASB 的 Zygisk 部分；连接状态请在 ASB 中查看",
    asb_zy_parked: "ASB 的 Zygisk 部分已暂停 (zygisk.off)",
    asb_zy_absent: "未安装 ASB 的 Zygisk 部分",
    asb_hint_absent: "AutoSystemBoost 是调优模块；KriZygisk 是它的 Zygisk 提供者",
    kernel: "内核",
    crash_protection: "崩溃保护",
    crash_protection_hint: "导致 Zygote 或 system_server 崩溃的模块会被停用至重启",
    denylist_mode: "DenyList 应用",
    denylist_mode_0: "忽略",
    denylist_mode_1: "不加载模块",
    denylist_mode_2: "加载模块",
    denylist_hint_0: "KriZygisk 不卸载挂载，并加载模块",
    denylist_hint_1: "卸载挂载，不加载模块",
    denylist_hint_2: "卸载挂载，并加载模块",
    dmesg_log: "日志写入 dmesg",
    dmesg_log_hint: "关键事件复制到内核日志，崩溃后仍保留",
    ms_loaded: "已加载",
    ms_dlopen_failed: "加载失败",
    ms_no_entry: "无入口点",
    ms_rejected: "被拒绝",
    ms_suspended: "停用至重启",
    suspended_banner: "{names}：导致 Zygote 或 system_server 崩溃，已停用至重启",
    diagnostics: "诊断",
    report_hint: "仅在点按时将报告保存到“下载”：状态、KriZygisk 日志及上次启动的 Zygote 和 system_server 崩溃。不包含排除列表。",
    report_button: "生成报告",
    report_saved: "报告已保存到“下载”",
    report_failed: "无法生成报告",
    hiding: "隐藏",
    hiding_kernel: "内核",
    hiding_sub_kernel: "由内核卸载，KriZygisk 不重复执行",
    hiding_sub_own: "由 KriZygisk 卸载",
    mem: "KriZygisk 内存：{m} MB",
    mem_parts: "监视器 {a} · 守护进程 {b}",
    mem_comp: "伴随进程 {c}",
    sdk: "SDK",
    abi: "ABI",
    running: "运行中",
    tracing: "追踪中",
    exec_gate: "exec 闸门",
    detached: "已释放 init",
    stopped: "已停止",
    exited: "已退出",
    injected: "已注入",
    not_injected: "未注入",
    crashed: "已崩溃",
    unknown: "未知",
    status_ok: "运行正常",
    status_ok_hint: "所有组件已注入并在运行",
    status_warn: "部分异常",
    status_warn_hint: "有组件未在运行，模块可能无法加载",
    status_down: "未运行",
    status_down_hint: "Zygisk 未启用，请尝试重启设备",
    status_unknown: "状态未知",
    status_unknown_hint: "无法读取当前状态",
    reload: "刷新",
    theme: "主题",
    theme_dark: "深色",
    theme_light: "浅色",
    theme_glass: "Liquid Glass",
    modules_none: "没有已启用的 Zygisk 模块",
    target: "目标",
    by_author: "作者",
    reloaded: "已刷新",
    safe_title: "安全模式",
    safe_hint: "Zygisk 已关闭：连续 {n} 次启动未完成。报告会保留相关记录。",
    safe_retry: "重试",
    apply_hint: "更新已安装，旧版本仍在运行。无需重启即可应用：快速重启 Android（约 20 秒，内核不重启）。",
    apply_hint_reboot: "更新已安装，旧版本仍在运行。重启设备以应用。",
    apply_now: "应用",
    apply_confirm: "再点一次确认",
    apply_started: "正在重启 Android…",
    safe_cleared: "重启后 KriZygisk 将再次启动",
    saved: "已保存",
    load_failed: "读取模块状态失败",
    save_failed: "保存设置失败",
    bridge_missing: "找不到支持的 WebUI bridge",
    anonymous_memory: "匿名内存",
    anonymous_memory_hint: "特化后隐藏模块的内存映射。更占内存：每个应用都保留一份模块代码的副本",
    custom_linker: "自定义链接器",
    custom_linker_hint: "不经过系统链接器加载模块（实验性）。此时 KriZygisk 的库会留在应用中",
    detach_init: "开机后释放 init",
    detach_init_hint: "无 exec 闸门时：开机后停止跟踪 init（PID 1），监视 Zygote，若其重启则重新跟踪 init。下次开机生效",
    plt_engine: "PLT Hook 引擎",
    plt_engine_hint: "ZN 模块的 PLT Hook 实现",
    app_exclude: "应用排除",
    app_exclude_hint: "勾选的用户应用不加载任何 Zygisk 模块。系统应用无法排除；更改在该应用下次启动时生效。",
    exclude_unmount: "同时卸载模块挂载",
    exclude_unmount_hint: "对已排除的应用隐藏模块挂载，效果同 DenyList",
    search_apps: "搜索名称或包名",
    user_apps: "用户应用",
    filter_all: "全部",
    filter_excluded: "已排除",
    apps_loading: "正在加载应用…",
    apps_failed: "无法获取应用列表",
    apps_none: "没有用户应用",
    apps_no_match: "没有匹配的应用",
    pending_restart: "待重启",
    shared_uid: "与另外 {n} 个包共用 UID，会一起切换",
    shared_uid_system: "与系统包共用 UID，无法排除",
    companion: "伴随进程",
    watch_title: "config.prop 监视",
    watch_mode: "模式",
    watch_state: "监视",
    watch_last: "上次重新加载",
    watch_reloads: "重新加载次数",
    watch_events: "事件",
    watch_reloads_fmt: "共 {t} · 已应用 {s} · 未更改 {u} · 错误 {e}",
    watch_events_fmt: "合并 {c} · 溢出 {o} · 重新监视 {r}",
    watch_hint: "在打开页面及点击刷新时更新；不会在后台运行。",
    wm_inotify: "事件 (inotify)",
    wm_degraded: "无监视：每次请求时读取",
    wm_error: "监视因错误停止：每次请求时读取",
    wm_starting: "启动中",
    wm_stopped: "已停止",
    wm_missing: "尚无状态（守护进程尚未写入）",
    ws_active: "正在监视目录",
    ws_ancestor: "等待目录出现",
    ws_lost: "未监视",
    wr_initial: "首次加载",
    wr_applied: "已应用",
    wr_unchanged: "未更改",
    wr_error: "已拒绝：沿用上次正确的列表",
    wr_none: "尚未",
    we_io: "读取错误",
    we_permission: "没有权限",
    we_too_large: "文件过大",
    we_not_utf8: "不是 UTF-8",
    we_nul: "文件含 NUL 字节",
    we_malformed: "损坏的行",
    we_bad_package: "无效的包名",
    we_bad_value: "无效的值",
    we_packages_list: "无法读取 packages.list",
    we_inotify_init: "inotify 不可用",
    we_watch_add: "无法添加监视",
    we_poll: "等待事件失败",
    we_read: "读取事件失败",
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
let appFilter = "all";

// excludedApps is what the UI shows; savedExcluded is what config.prop holds. initialExcluded
// is the list when the page opened, used to flag apps that need a restart.
let excludedApps = new Set();
let savedExcluded = new Set();
let initialExcluded = null;

// Every config.prop write goes through this chain so concurrent toggles cannot clobber the
// shared temp file or each other's keys.
let configWrite = Promise.resolve();

const $ = (id) => document.getElementById(id);

// Theme: dark (AMOLED), light or Liquid Glass. index.html applies the stored choice before the
// first paint; this keeps the switch, the browser chrome colour and the stored value in step.
function currentTheme() {
  const t = document.documentElement.getAttribute("data-theme");
  return THEMES.includes(t) ? t : "dark";
}

function updateThemeButtons() {
  const theme = currentTheme();
  document.querySelectorAll("#theme-toggle button[data-theme-choice]").forEach((button) => {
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
  document.addEventListener("click", (event) => {
    if (!langMenu.hidden && !event.target.closest(".lang-wrap")) setLangMenu(false);
  });
  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape" && !langMenu.hidden) {
      setLangMenu(false);
      $("btn-lang").focus();
    }
  });

  // Device and diagnostics in one row, active modules in a row of its own; each button opens its panel under its row, one at a time.
  document.querySelectorAll(".fold-btn").forEach((button) => {
    button.addEventListener("click", () => setFold(button.getAttribute("aria-expanded") === "true" ? null : button.id.replace("btn-fold-", "")));
  });

  langMenu.addEventListener("click", (event) => {
    const button = event.target.closest("button[data-lang]");
    if (button) setLangMenu(false);
    if (button && button.dataset.lang !== currentLang) {
      currentLang = button.dataset.lang;
      try {
        localStorage.setItem(LANG_STORAGE_KEY, currentLang);
      } catch (_) {
        // Storage may be unavailable in some WebViews; the choice then lasts this session.
      }
      applyTranslations();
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
        showToast("saved");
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

  $("btn-reload").addEventListener("click", () => {
    refresh(true);
  });
  $("anonymous-memory").addEventListener("change", (event) => {
    saveToggle(event.target, "anonymous_memory");
  });
  $("custom-linker").addEventListener("change", (event) => {
    saveToggle(event.target, "custom_linker");
  });
  $("detach-init").addEventListener("change", (event) => {
    saveToggle(event.target, "detach_init_after_boot");
  });
  $("crash-protection").addEventListener("change", (event) => {
    saveToggle(event.target, "crash_protection");
  });
  $("dmesg-log").addEventListener("change", (event) => {
    saveToggle(event.target, "dmesg_log");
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
  $("btn-report").addEventListener("click", createReport);
  $("btn-safe-retry").addEventListener("click", clearSafeMode);
  $("btn-apply").addEventListener("click", applyUpdate);
  $("exclude-unmount").addEventListener("change", (event) => {
    saveToggle(event.target, "exclude_unmount");
  });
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
  applyTranslations();
  refresh(false);
});

// A saved choice wins (the KriZygisk key, else the inherited one); otherwise Russian,
// the fork's default, except for a Chinese system language. "ru", "ru-RU", "ru_RU" all map to ru.
function pickInitialLanguage() {
  try {
    for (const key of [LANG_STORAGE_KEY, LEGACY_LANG_STORAGE_KEY]) {
      // Four languages: Russian, English, Chinese and Arabic. An earlier Traditional or
      // Simplified Chinese choice maps to the one Chinese.
      const raw = localStorage.getItem(key);
      const stored = raw === "zh-Hans" || raw === "zh-Hant" ? "zh" : raw;
      if (stored && Object.prototype.hasOwnProperty.call(I18N, stored)) {
        return stored;
      }
    }
  } catch (_) {
    // Fall through to the browser language.
  }
  const language = String(navigator.language || "").toLowerCase();
  if (language.startsWith("ru")) {
    return "ru";
  }
  if (language.startsWith("zh")) {
    return "zh";
  }
  if (language.startsWith("ar")) {
    return "ar";
  }
  return "ru";
}

function t(key, vars) {
  const local = I18N[currentLang] || I18N.ru;
  let text = local[key] !== undefined ? local[key] : (I18N.ru[key] !== undefined ? I18N.ru[key] : key);
  if (vars) {
    Object.keys(vars).forEach((name) => {
      text = text.replace(`{${name}}`, vars[name]);
    });
  }
  return text;
}

function applyTranslations() {
  document.documentElement.lang = currentLang;
  // Arabic is written right to left; the page mirrors, values in .mono stay left to right.
  document.documentElement.dir = currentLang === "ar" ? "rtl" : "ltr";
  document.querySelectorAll("[data-i18n]").forEach((element) => {
    element.textContent = t(element.getAttribute("data-i18n"));
  });
  document.querySelectorAll("[data-i18n-placeholder]").forEach((element) => {
    element.placeholder = t(element.getAttribute("data-i18n-placeholder"));
  });
  document.querySelectorAll("[data-i18n-aria]").forEach((element) => {
    element.setAttribute("aria-label", t(element.getAttribute("data-i18n-aria")));
  });
  document.querySelectorAll("#lang-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.lang === currentLang));
  });
  $("v-lang-code").textContent = currentLang.toUpperCase();
  updatePltEngineButtons();
  updateDenylistButtons();

  renderOverview();
  renderApps();
}

let currentDenylistMode = "2";
function updateDenylistButtons() {
  document.querySelectorAll("#denylist-mode-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.mode === currentDenylistMode));
  });
  $("denylist-mode-hint").textContent = t(`denylist_hint_${currentDenylistMode}`);
}

// Builds the report archive on request only (diagnostics.sh export) and shows where it went.
async function createReport() {
  const exec = getExec();
  const button = $("btn-report");
  if (!exec || button.disabled) return;
  button.disabled = true;
  try {
    const result = await exec(`sh ${MODULE_DIR}/diagnostics.sh export`);
    const path = String(result.stdout || "").trim().split("\n").pop();
    const good = result.code === 0 && /^\/[A-Za-z0-9_./-]+\.tar\.gz$/.test(path);
    $("v-report").textContent = good ? path : "";
    showToast(good ? "report_saved" : "report_failed", !good);
  } finally {
    button.disabled = false;
  }
}

function updatePltEngineButtons() {
  document.querySelectorAll("#plt-engine-select button").forEach((button) => {
    button.setAttribute("aria-pressed", String(button.dataset.engine === currentPltEngine));
  });
}

function setTab(tab) {
  currentTab = tab;
  $("view-overview").hidden = tab !== "overview";
  $("view-apps").hidden = tab !== "apps";
  document.querySelectorAll(".tabbar button").forEach((button) => {
    if (button.dataset.tab === tab) {
      button.setAttribute("aria-current", "page");
    } else {
      button.removeAttribute("aria-current");
    }
  });
  window.scrollTo(0, 0);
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

function escapeHtml(text) {
  return String(text)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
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
  const known = {
    "64": "64-bit",
    "32": "32-bit",
    arm64: "64-bit",
    "arm64-v8a": "64-bit",
    "x86_64": "64-bit",
    x86: "32-bit",
    "armeabi-v7a": "32-bit",
  };
  return known[rawAbi] || rawAbi;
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
  const version = rootData.version_text || rootData.version;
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
  $("v-asb").textContent = [version ? `AutoSystemBoost ${version}` : "AutoSystemBoost", state].join(" · ");
  const zy = { present: "asb_zy_present", parked: "asb_zy_parked", absent: "asb_zy_absent" }[asb.zygisk];
  $("v-asb-sub").textContent = zy ? t(zy) : "";
}

// Vendor skins report their version through their own properties; show whichever is set.
function formatRomInfo(rom) {
  const oplus = rom["ro.build.version.oplusrom.display"] || rom["ro.build.version.oplusrom"];
  if (oplus) {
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
function parseDaemonModules(data) {
  if (!data.modules_list) {
    return [];
  }
  try {
    const parsed = JSON.parse(data.modules_list);
    if (Array.isArray(parsed)) {
      return parsed.map((item) => {
        if (typeof item === "object" && item !== null) {
          return {
            id: String(item.name || "").trim(),
            type: item.type === "next" ? "next" : "zygisk",
            target: item.target ? String(item.target).trim() : "",
            companion: Boolean(item.companion),
          };
        }
        return { id: String(item).trim(), type: "zygisk", target: "", companion: false };
      }).filter((m) => m.id.length > 0);
    }
  } catch (_) {
    return data.modules_list.split(",").map((item) => ({
      id: item.trim(),
      type: "zygisk",
      target: "",
      companion: false,
    })).filter((m) => m.id.length > 0);
  }
  return [];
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
      author: props.author || "",
      description: props.description || "",
    };
  });
}

// Merges the filesystem scan (names, versions, descriptions) with the daemon's view
// (ZN type, targets, companions) keyed by module id.
function mergeModules(scanned, reported) {
  const byId = new Map(reported.map((m) => [m.id, m]));
  const merged = scanned.map((mod) => {
    const info = byId.get(mod.id);
    byId.delete(mod.id);
    return {
      ...mod,
      type: info ? info.type : "zygisk",
      target: info ? info.target : "",
      companion: info ? info.companion : false,
    };
  });
  byId.forEach((info) => {
    merged.push({ id: info.id, name: info.id, version: "", author: "", description: "", ...info });
  });
  return merged;
}

// modules.status (what each module did where the daemon last asked) and the crash guard's
// suspensions: module id -> one fixed code. Anything else in the files is ignored.
const MODULE_STATES = new Set(["loaded", "dlopen_failed", "no_entry", "rejected", "suspended"]);
function parseModuleStatus(statusText, crashText) {
  const out = new Map();
  String(statusText || "").split("\n").forEach((line) => {
    const m = /^module=([A-Za-z0-9._+@-]{1,128})\|([a-z_]+)$/.exec(line.trim());
    if (m && MODULE_STATES.has(m[2])) out.set(m[1], m[2]);
  });
  String(crashText || "").split("\n").forEach((line) => {
    const m = /^suspended=([A-Za-z0-9._+@-]{1,128})$/.exec(line.trim());
    if (m) out.set(m[1], "suspended");
  });
  return out;
}

function moduleStateBadge(state) {
  if (!state) return "";
  const cls = state === "loaded" ? "badge-next" : state === "suspended" ? "badge-warn" : "badge-bad";
  return `<span class="badge ${cls}" data-state="${state}">${escapeHtml(t(`ms_${state}`))}</span>`;
}

// Opens one fold panel ("env", "modules" or "diag") and closes the others; null closes all.
function setFold(name) {
  ["env", "modules", "diag"].forEach((n) => {
    const open = n === name;
    $(`panel-${n}`).hidden = !open;
    $(`btn-fold-${n}`).setAttribute("aria-expanded", String(open));
  });
}

function renderModules(modules) {
  const list = $("module-list");
  const states = (snapshot && snapshot.moduleStatus) || new Map();
  const suspended = modules.filter((m) => states.get(m.id) === "suspended").map((m) => m.name);
  const banner = $("v-suspended");
  banner.hidden = suspended.length === 0;
  banner.textContent = suspended.length ? t("suspended_banner", { names: suspended.join(", ") }) : "";
  $("v-modules-count").textContent = String(modules.length);
  // The folded card still names what is loaded; a suspended module opens it.
  $("v-modules-sub").textContent = suspended.length
    ? t("suspended_banner", { names: suspended.join(", ") })
    : modules.map((m) => m.name).join(" · ");
  $("v-modules-sub").classList.toggle("is-warn", suspended.length > 0);
  if (suspended.length) setFold("modules");
  if (!modules.length) {
    list.innerHTML = `<p class="empty">${escapeHtml(t("modules_none"))}</p>`;
    return;
  }

  list.innerHTML = modules.map((mod) => {
    const isNext = mod.type === "next";
    const badges = [
      `<span class="badge ${isNext ? "badge-next" : "badge-zygisk"}">${isNext ? "ZN" : "Zygisk"}</span>`,
    ];
    if (mod.companion) {
      badges.push(`<span class="badge badge-companion">${escapeHtml(t("companion"))}</span>`);
    }
    const stateBadge = moduleStateBadge(states.get(mod.id));
    if (stateBadge) badges.push(stateBadge);
    const meta = [];
    if (isNext && mod.target && mod.target !== "zygote") {
      meta.push(`<span>${escapeHtml(t("target"))}: <span class="mono">${escapeHtml(mod.target)}</span></span>`);
    }
    if (mod.author) {
      meta.push(`<span>${escapeHtml(t("by_author"))} ${escapeHtml(mod.author)}</span>`);
    }

    return `
      <article class="module">
        <div class="module-head">
          <h3 class="module-name">${escapeHtml(mod.name)}</h3>
          ${mod.version ? `<span class="module-version">${escapeHtml(mod.version)}</span>` : ""}
        </div>
        ${mod.description ? `<p class="module-desc">${escapeHtml(mod.description)}</p>` : ""}
        <div class="module-meta">${badges.join("")}${meta.join(" · ")}</div>
      </article>
    `;
  }).join("");
}

// ---------------------------------------------------------------------------
// Status command

function decodeBase64Utf8(b64) {
  if (!b64) return "";
  try {
    const binary = atob(b64.replace(/\s+/g, ""));
    const bytes = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; i++) {
      bytes[i] = binary.charCodeAt(i);
    }
    return new TextDecoder().decode(bytes);
  } catch (e) {
    console.error("Base64 decode error:", e);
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
    prop: decodeBase64Utf8(sections.PROP || ""),
    root: decodeBase64Utf8(sections.ROOT || ""),
    rom: decodeBase64Utf8(sections.ROM || ""),
    config: decodeBase64Utf8(sections.CONFIG || ""),
    modules: decodeBase64Utf8(sections.MODULES || ""),
    watch: decodeBase64Utf8(sections.WATCH || ""),
    hiding: decodeBase64Utf8(sections.KH || ""),
    crash: decodeBase64Utf8(sections.CP || ""),
    moduleStatus: decodeBase64Utf8(sections.MS || ""),
    asb: decodeBase64Utf8(sections.ASB || ""),
    mem: decodeBase64Utf8(sections.MEM || ""),
    monitorMode: decodeBase64Utf8(sections.MM || "").trim(),
    guard: decodeBase64Utf8(sections.BG || ""),
    apply: decodeBase64Utf8(sections.AP || ""),
  };
}

function unifiedStatusCommand() {
  return [
    'dump_all() {',
    '  echo "---PROP---"',
    `  base64 < ${PROP_PATH} 2>/dev/null`,
    '  echo "---ROOT---"',
    '  {',
    '    r="Unknown"',
    '    pidof apd >/dev/null 2>&1 && r="APatch"',
    '    pidof fpd >/dev/null 2>&1 && r="FolkPatch"',
    '    [ -d /data/adb/ksu ] && r="KernelSU"',
    '    pidof magiskd >/dev/null 2>&1 && r="Magisk"',
    '    echo "root=$r"',
    '    if [ "$r" = "APatch" ] || [ "$r" = "FolkPatch" ]; then',
    '      if command -v apd >/dev/null 2>&1; then',
    '        v=$(apd -V 2>/dev/null | head -n 1)',
    '        [ -n "$v" ] && echo "version_text=$v"',
    '      fi',
    '    elif [ "$r" = "KernelSU" ]; then',
    '      if command -v ksud >/dev/null 2>&1; then',
    '        v=$(ksud -V 2>/dev/null | head -n 1)',
    '        [ -n "$v" ] && echo "version_text=$v"',
    '      fi',
    '    elif [ "$r" = "Magisk" ]; then',
    '      if command -v magisk >/dev/null 2>&1; then',
    '        v=$(magisk -v 2>/dev/null | head -n 1)',
    '        [ -n "$v" ] && echo "version_text=$v"',
    '      fi',
    '    fi',
    '  } | base64',
    '  echo "---ROM---"',
    '  {',
    '    for p in ro.build.version.oplusrom.display ro.build.version.oplusrom ro.mi.os.version.name ro.miui.ui.version.name ro.build.version.oneui; do',
    '      v=$(getprop "$p")',
    '      [ -n "$v" ] && echo "$p=$v"',
    '    done',
    '  } | base64',
    '  echo "---ASB---"',
    '  {',
    `    a=${ASB_MODULE_DIR}`,
    '    if [ -f "$a/module.prop" ]; then',
    '      echo "installed=1"',
    '      sed -n "s/^version=/version=/p;s/^versionCode=/version_code=/p" "$a/module.prop" | head -n 2',
    '      [ -f "$a/disable" ] && echo "disabled=1"',
    '      [ -f "$a/remove" ] && echo "remove=1"',
    '      if [ -f "$a/zygisk/arm64-v8a.so" ] || [ -f "$a/zygisk/armeabi-v7a.so" ]; then echo "zygisk=present"',
    '      elif [ -d "$a/zygisk.off" ]; then echo "zygisk=parked"',
    '      else echo "zygisk=absent"; fi',
    '    else',
    '      echo "installed=0"',
    '    fi',
    '  } | base64',
    '  echo "---CONFIG---"',
    `  base64 < ${CONFIG_PATH} 2>/dev/null`,
    '  echo "---MODULES---"',
    '  {',
    '    for d in /data/adb/modules/*; do',
    '      [ -d "$d" ] || continue',
    '      [ -f "$d/disable" ] && continue',
    '      [ -f "$d/remove" ] && continue',
    '      has_zy=0',
    '      if [ -f "$d/zygisk/arm64-v8a.so" ] || [ -f "$d/zygisk/armeabi-v7a.so" ] || [ -f "$d/zygisk/x86_64.so" ] || [ -f "$d/zygisk/x86.so" ] || [ -f "$d/zn_modules.txt" ]; then',
    '        has_zy=1',
    '      fi',
    '      [ "$has_zy" -eq 1 ] || continue',
    `      echo "${MODULE_MARKER}\${d##*/}"`,
    '      cat "$d/module.prop" 2>/dev/null',
    '      echo',
    '    done',
    '  } | base64',
    '  echo "---WATCH---"',
    `  base64 < ${WATCH_STATUS_PATH} 2>/dev/null`,
    '  echo "---KH---"',
    `  base64 < ${KH_STATUS_PATH} 2>/dev/null`,
    '  echo "---CP---"',
    `  base64 < ${CONFIG_DIR}/crash_protection.status 2>/dev/null`,
    '  echo "---MS---"',
    `  base64 < ${CONFIG_DIR}/modules.status 2>/dev/null`,
    '  echo "---BG---"',
    `  base64 < ${CONFIG_DIR}/boot_guard.status 2>/dev/null`,
    '  echo "---AP---"',
    `  { [ -f ${MODULE_DIR}/.apply_pending ] && echo pending=1; command -v ksud >/dev/null 2>&1 && ksud 2>&1 | grep -q soft-reboot && echo soft=1; } | base64`,
    '  echo "---MM---"',
    `  base64 < ${CONFIG_DIR}/monitor_mode 2>/dev/null`,
    '  echo "---MEM---"',
    // Proportional memory (PSS, shared pages split between their users) of KriZygisk's own
    // processes: monitor, daemons and companions. One ps call; RSS where smaps_rollup is absent.
    '  ps -A -o pid,args 2>/dev/null | while read -r pid a rest; do',
    '    n=${a##*/}',
    '    case "$n" in zygisk-ptrace32|zygisk-ptrace64|zygiskd32|zygiskd64|zygiskd32-*|zygiskd64-*) ;; *) continue ;; esac',
    '    k=$(sed -n "s/^Pss: *\\([0-9]*\\) kB/\\1/p" /proc/$pid/smaps_rollup 2>/dev/null)',
    '    [ -n "$k" ] || k=$(sed -n "s/^VmRSS: *\\([0-9]*\\) kB/\\1/p" /proc/$pid/status 2>/dev/null)',
    '    [ -n "$k" ] && echo "$n $k"',
    '  done | base64',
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
  }, isError ? 2600 : 1200);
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
      crash: sections.crash,
      moduleStatus: parseModuleStatus(sections.moduleStatus, sections.crash),
      mem: parseMemory(sections.mem),
      monitorMode: sections.monitorMode,
      guard: parseProp(sections.guard),
      apply: parseProp(sections.apply),
    };
    renderOverview();

    // A toggle queued while the status command ran is newer than what it read, so keep
    // the UI state instead of overwriting it with the stale config.prop snapshot.
    if (configWrite === writeBeforeRead) {
      const config = parseProp(sections.config);
      $("anonymous-memory").checked = config.anonymous_memory === "1";
      $("custom-linker").checked = config.custom_linker === "1";
      $("detach-init").checked = config.detach_init_after_boot === "1";
      $("crash-protection").checked = config.crash_protection !== "0";
      $("dmesg-log").checked = config.dmesg_log === "1";
      currentDenylistMode = ["0", "1", "2"].includes(config.denylist_mode) ? config.denylist_mode : "2";
      updateDenylistButtons();
      $("exclude-unmount").checked = config.exclude_unmount !== "0";
      currentPltEngine = ["yukiplt", "bytehook", "lsplt"].includes(config.plt_engine)
        ? config.plt_engine
        : "yukiplt";
      updatePltEngineButtons();
      savedExcluded = new Set(
        (config.exclude_apps || "").split(",").map((p) => p.trim()).filter(Boolean),
      );
      excludedApps = new Set(savedExcluded);
      if (!initialExcluded) {
        initialExcluded = new Set(savedExcluded);
      }
    }

    if (appsState !== "ready" || showSuccessToast) {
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
  $("v-root").textContent = rootText;
  const romText = formatRomInfo(rom);
  $("v-rom").textContent = romText || "-";
  $("t-rom").hidden = !romText;
  renderAsb(snapshot.asb || {});
  $("v-kernel").textContent = data.device_kernel || "-";
  $("v-sdk").textContent = data.device_sdk || "-";
  $("v-abi").textContent = data.device_abi || "-";
  $("v-env-sub").textContent = [normalizeRootName(root.root || data.root_implementation) || "", romText, data.device_sdk ? `SDK ${data.device_sdk}` : ""]
    .filter((x) => x && x !== "Unknown").join(" · ");
  $("v-subtitle").textContent = [shortVersion(data.version), rootText !== "-" ? rootText : ""]
    .filter(Boolean).join(" · ") || "-";

  const monitor = normalizeStatus(data.monitor_status);
  const zygote = getAbiStatus(data, "zygote");
  const daemon = getAbiStatus(data, "daemon");
  const abiLabel = formatAbiLabel(zygote.rawAbi || daemon.rawAbi);
  // The ABI part is isolated left to right, so "(64-bit)" keeps its shape in Arabic.
  const abiPart = abiLabel ? ` \u2066(${abiLabel})\u2069` : "";
  $("l-zygote").textContent = `${t("zygote")}${abiPart}`;
  $("l-daemon").textContent = `${t("daemon")}${abiPart}`;
  renderStatus("v-monitor", monitor);
  // With the KRILIKD exec gate the monitor does not trace init; module.prop keeps "tracing"
  // for compatibility, the label says what actually happens.
  if (monitor === "tracing" && snapshot.monitorMode === "exec_gate") {
    $("v-monitor").textContent = t("exec_gate");
  }
  renderStatus("v-zygote", zygote.status);
  renderStatus("v-daemon", daemon.status);
  renderHero(overallTone(monitor, zygote.status, daemon.status));
  renderSafeMode(snapshot.guard || {});
  renderApplyPending(snapshot.apply || {});

  renderModules(modules);
  renderWatch(snapshot.watch);
  renderHiding(snapshot.hiding);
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
    const r = /^(zygisk-ptrace(?:32|64)|zygiskd(?:32|64)(-\S+)?)\s+(\d{1,9})$/.exec(line.trim());
    if (!r) continue;
    const kb = Number(r[3]);
    if (r[1].startsWith("zygisk-ptrace")) m.monitor += kb;
    else if (r[2]) { m.companion += kb; m.companions += 1; }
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

// Boot guard (diagnostics.sh): this boot runs without Zygisk after boots that did not complete.
function renderSafeMode(g) {
  const safe = g.state === "safe";
  $("v-safe").hidden = !safe;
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
  try { await exec("ksud soft-reboot >/dev/null 2>&1 &"); } finally { button.disabled = false; }
}

async function clearSafeMode() {
  const exec = getExec();
  const button = $("btn-safe-retry");
  if (!exec || button.disabled) return;
  button.disabled = true;
  try {
    const result = await exec(`sh ${MODULE_DIR}/diagnostics.sh guard-clear`);
    const good = result.code === 0;
    if (good) $("v-safe").hidden = true;
    showToast(good ? "safe_cleared" : "load_failed", !good);
  } finally {
    button.disabled = false;
  }
}

function renderFailure() {
  renderStatus("v-monitor", "unknown");
  renderStatus("v-zygote", "unknown");
  renderStatus("v-daemon", "unknown");
  renderHero("unknown");
  $("v-subtitle").textContent = "-";
  $("v-env-sub").textContent = "";
  $("v-root").textContent = "-";
  $("v-kernel").textContent = "-";
  $("v-asb").textContent = "-";
  $("v-asb-sub").textContent = "";
  $("t-asb").classList.remove("is-on");
  $("v-sdk").textContent = "-";
  $("v-abi").textContent = "-";
  $("l-zygote").textContent = t("zygote");
  $("l-daemon").textContent = t("daemon");
  renderModules([]);
  renderWatch({});
  renderHiding({});
  renderMemory(null);
  renderSafeMode({});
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
  // "SUSFS v1.5.9" is isolated left to right so it keeps its shape in Arabic.
  const susfs = code(h.susfs) === "detected" ? ` · \u2066SUSFS${version ? ` ${version}` : ""}\u2069` : "";
  $("v-hiding").textContent = kernel ? `${t("hiding_kernel")}${susfs}` : "KriZygisk";
  $("v-hiding").dataset.tone = kernel ? "good" : "";
  $("v-hiding-sub").textContent = t(kernel ? "hiding_sub_kernel" : "hiding_sub_own");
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

function renderWatch(w) {
  const mode = code(w.watcher_mode);
  $("v-watch-mode").textContent = mode ? t(`wm_${mode}`) : t("wm_missing");
  $("v-watch-mode").dataset.tone = mode === "inotify" ? "good" : (mode ? "warn" : "");
  const state = code(w.watcher_watch_state);
  $("v-watch-state").textContent = state ? t(`ws_${state}`) : "-";
  // The folded Diagnostics button names the watcher state (red when it is not watching).
  $("v-diag-sub").textContent = state ? t(`ws_${state}`) : "";
  $("v-diag-sub").classList.toggle("is-warn", state === "lost");
  const result = code(w.last_result) || "none";
  const error = code(w.last_error);
  $("v-watch-last").textContent = t(`wr_${result}`) + (error && error !== "none" ? ` · ${t(`we_${error}`)}` : "");
  $("v-watch-last").dataset.tone = result === "error" ? "bad" : "";
  $("v-watch-reloads").textContent = mode ? t("watch_reloads_fmt", {
    t: count(w.reload_total), s: count(w.reload_success), u: count(w.reload_unchanged), e: count(w.reload_error),
  }) : "-";
  $("v-watch-events").textContent = mode ? t("watch_events_fmt", {
    c: count(w.coalesced_events_total), o: count(w.overflow_total), r: count(w.rewatch_total),
  }) : "-";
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
  return exec(
    `mkdir -p ${CONFIG_DIR} && ` +
    `{ if [ -f ${CONFIG_PATH} ]; then grep -v '^${key}=' ${CONFIG_PATH}; fi; ` +
    `printf '${key}=${value}\\n'; } > ${CONFIG_PATH}.tmp && ` +
    `mv ${CONFIG_PATH}.tmp ${CONFIG_PATH} && chmod 0644 ${CONFIG_PATH} && ` +
    `(chcon u:object_r:system_file:s0 ${CONFIG_PATH} 2>/dev/null || true) && ` +
    `(chown system:system ${CONFIG_PATH} 2>/dev/null || true)`,
  );
}

// Queues a write; getValue runs when the write starts, so it always sees the latest state.
function queueConfigWrite(key, getValue) {
  const run = configWrite.then(() => setConfigValue(key, getValue()));
  configWrite = run.catch(() => {});
  return run;
}

async function saveToggle(input, key) {
  const enabled = input.checked;
  input.disabled = true;
  const result = await queueConfigWrite(key, () => (enabled ? "1" : "0"));
  input.disabled = false;

  if (result.code !== 0) {
    input.checked = !enabled;
    showToast("save_failed", true);
    return;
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
  ].join("\n");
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

  const [pmPart, uidPart = ""] = result.stdout.split("---UIDS---");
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
  return Boolean(initialExcluded) && excludedApps.has(pkg) !== initialExcluded.has(pkg);
}

function renderAppCounts() {
  const excluded = excludedUserCount();
  $("v-excluded-count").textContent = String(excluded);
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

  if (appsState !== "ready") {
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
    const initial = (title.replace(/^[^A-Za-z0-9\p{L}]+/u, "").charAt(0) || "?").toUpperCase();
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
  if (isLocked(app)) {
    return;
  }
  const group = groupOf(app);
  group.forEach((member) => {
    if (excluded) {
      excludedApps.add(member);
    } else {
      excludedApps.delete(member);
    }
  });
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
    renderApps();
    showToast("save_failed", true);
    return;
  }
  savedExcluded = new Set(written ? written.split(",") : []);
  showToast("saved");
}
