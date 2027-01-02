# KriZygisk

## V6

- 🔎 LSPosed and Vector: the Action button and the report say whether their service runs and whether the module got into system_server. That is what "Not installed" in the LSPosed manager depends on.
- 🧩 "Only selected" in a module's app choice keeps system_server and the shell switched on by default, so LSPosed no longer drops out of the system unnoticed.
- 🐧 KRILIKD kernel: the Device page shows its build, components and the exec gate state with the reason; the report carries the same. The root tile names SukiSU Nova.
- 🪝 ByteHook: a hook it could not place goes to LSPlt instead of being reported as done. LSPlt restores every slot of a function.
- 🧾 `status.json` no longer loses dashes and repeated lines on the phone.
- 💤 The daemon no longer wakes up for every file the system saves in `/data/system`.
- 📉 Fewer reads counted in `/proc/self/io` at app start: daemon replies come through `recv()`, a module's ELF headers take one read instead of two, and Zygote finds the CFI shadow once before forking, so an app no longer scans its memory map for it when a module is registered (the scans made when libzygisk unloads itself stay). Ordinary and isolated apps gain alike, so this alone does not remove a difference a detector sees between the two. Not yet tried on a phone.

**Русский**

- 🔎 LSPosed и Vector: кнопка «Действие» и отчёт пишут, работает ли их служба и попал ли модуль в system_server. От этого зависит надпись «Не установлен» в менеджере LSPosed.
- 🧩 «Только выбранные» в выборе приложений модуля по умолчанию оставляет включёнными system_server и shell, поэтому LSPosed больше не выпадает из системы незаметно.
- 🐧 Ядро KRILIKD: страница «Устройство» показывает его сборку, компоненты и состояние шлюза exec с причиной; то же есть в отчёте. Плитка root называет SukiSU Nova.
- 🪝 ByteHook: хук, который он не смог поставить, переходит к LSPlt, а не считается готовым. LSPlt возвращает все места функции.
- 🧾 `status.json` на телефоне больше не теряет дефисы и повторяющиеся строки.
- 💤 Служба больше не просыпается на каждый файл, который система сохраняет в `/data/system`.
- 📉 Меньше чтений, которые считает `/proc/self/io` при запуске приложения: ответы службы приходят через `recv()`, заголовки ELF модуля читаются за один раз вместо двух, а Zygote находит теневую область CFI один раз до форка, и приложению больше не нужно искать её в карте памяти при регистрации модуля (поиск при выгрузке libzygisk остаётся). Обычные и изолированные процессы выигрывают одинаково, поэтому само по себе это не убирает разницу между ними, которую видит детектор. На телефоне ещё не проверено.

## V5

- 🪝 YukiPLT and ByteHook updated. YukiPLT now also catches calls made through a pointer a library keeps in its data.
- 🛡️ fdsan, Android's file descriptor guard, is no longer left off in apps.
- 👁️ The Report button plays a rite while the archive is built; the report no longer shows the signature table as missing.
- 🔄 The notice about an installed update is calm and says a quick Android restart is enough where the root manager supports it.

---

- 🪝 YukiPLT и ByteHook обновлены. YukiPLT теперь ловит и вызовы через указатель, который библиотека хранит в своих данных.
- 🛡️ fdsan, защита файловых дескрипторов Android, больше не остаётся выключенной в приложениях.
- 👁️ Кнопка «Отчёт» показывает ритуал, пока собирается архив; отчёт больше не пишет, что таблицы сигнатур нет.
- 🔄 Надпись об установленном обновлении стала спокойной и говорит, что достаточно быстрого перезапуска Android, если его умеет root-менеджер.

---
## v4.9.7

- 🧹 The text of the memory map, the mount table and `config.prop` no longer stays in freed app memory.
- 🛡️ Hooks are removed and traces hidden in apps and system_server even if Android's original native methods could not be put back.
- ⏱️ Magisk: root granted for a limited time stops counting when it ends.
- 🧮 32-bit ABIs: module mappings with a very large file number are hidden too.

---

- 🧹 Текст карты памяти, таблицы монтирований и `config.prop` больше не остаётся в освобождённой памяти приложений.
- 🛡️ Хуки снимаются и следы скрываются в приложениях и system_server, даже если исходные нативные методы Android вернуть не удалось.
- ⏱️ Magisk: root, выданный на время, перестаёт считаться выданным по окончании срока.
- 🧮 32-битные ABI: отображения модулей с очень большим номером файла тоже скрываются.

---
## v4.9.6

- 🧩 FinaSU sees KriZygisk: Zygisk modules no longer carry "Zygisk required", and their WebUI and Action buttons work again. If FinaSU's built-in Zygisk is switched on, it steps aside for KriZygisk.
- 🏷️ The WebUI names FinaSU as the root manager, also while the KernelSU Next app is still installed.

---

- 🧩 FinaSU видит KriZygisk: у модулей Zygisk больше нет метки «Сначала включите Zygisk», их кнопки WebUI и «Действие» снова работают. Если включён встроенный Zygisk FinaSU, он уступает место KriZygisk.
- 🏷️ WebUI называет менеджер root FinaSU, даже если приложение KernelSU Next ещё установлено.

---
## v4.9.4

- 🟢 After updating over an already-running KriZygisk, the WebUI apply banner and the module card now say it stays active on the previous version and that a quick Android restart (or a reboot) applies the update when convenient — no misleading "reboot required" while protection is in fact live.
- 👆 Swipe left or right to move between the Overview, Settings, Device and Apps tabs (parity with AutoSystemBoost). Only decisive horizontal gestures count, so vertical scrolling is untouched.

---

- 🟢 После обновления поверх уже работающего KriZygisk баннер применения в WebUI и карточка модуля теперь пишут, что он остаётся активен на прошлой версии, а быстрый перезапуск Android (или перезагрузка) применит обновление когда удобно — без ложного «требуется перезагрузка», пока защита на деле работает.
- 👆 Свайп влево/вправо листает между вкладками «Обзор», «Настройки», «Устройство» и «Приложения» (как в AutoSystemBoost). Засчитываются только уверенные горизонтальные жесты, поэтому вертикальная прокрутка не страдает.

---
## v4.9.3

- 🧮 The `/proc/maps` parser reads the inode field as a 64-bit unsigned integer, so a large inode is no longer truncated on the 32-bit ABIs (armeabi-v7a, x86). No change on 64-bit.

---

- 🧮 Парсер `/proc/maps` читает поле inode как 64-битное беззнаковое, поэтому большой inode больше не обрезается на 32-битных ABI (armeabi-v7a, x86). На 64-битных без изменений.

---
## v4.9.2

- 🔐 The init-agent bridge library is installed readable by root only: it is loaded only inside init (PID 1), so no system or app context reads it, unlike `libzygisk.so`. The init-agent path is off by default, so the default build is unaffected.

---

- 🔐 Библиотека init-моста ставится доступной для чтения только root: её открывают лишь внутри init (PID 1), поэтому ни системный, ни прикладной контекст её не читает, в отличие от `libzygisk.so`. Путь init-моста по умолчанию выключен, так что обычная сборка не затронута.

---
## v4.9.1

- 🔐 The module's service files are writable by root only: the daemon, the monitor and the scripts create them that way, and the installer corrects those an earlier version left.
- 📖 README: how "Umount modules" looks with SUSFS 2.x, and why root still sees the mounts.

---

- 🔐 Служебные файлы модуля доступны для записи только root: так их создают демон, монитор и скрипты, а установщик исправляет оставшиеся от прежней версии.
- 📖 README: как «Размонтировать модули» выглядит с SUSFS 2.x и почему root по-прежнему видит монтирования.

---
## v4.9

- 🪪 Its own module id, `krizygisk` instead of `zygisksu`: tools that go by the id no longer take KriZygisk for another Zygisk. Settings are kept, and the old card goes by itself after the reboot.
- 🧭 One Zygisk only, checked more closely: the installer also stops next to the Zygisk built into SukiSU Ultra and FolkPatch, and KriZygisk sits a boot out if another one is switched on later.
- 🌍 WebUI in 15 languages; a language is read only when it is chosen.
- ✨ A livelier WebUI: status lights breathe, cards come in one after another. Nothing moves once the page is closed or with "remove animations".
- 🍃 Less work at boot and in the WebUI: shorter waits between monitor and daemon, a lighter status command, no needless rewrite of the module card.
- 🪝 Newer hook engines: Dobby's riscv64 part and YukiPLT.
- 🛠 Memory use is also shown on kernels without `smaps_rollup`; the installer stops when a damaged ZIP cannot unpack the WebUI.

---

- 🪪 Собственный id модуля: `krizygisk` вместо `zygisksu`. Программы, которые смотрят на id, больше не принимают KriZygisk за чужой Zygisk. Настройки сохраняются, старая карточка исчезает сама после перезагрузки.
- 🧭 Строже правило «только один Zygisk»: установщик останавливается и рядом со встроенным Zygisk в SukiSU Ultra и FolkPatch, а если другой включили позже, KriZygisk пропускает эту загрузку.
- 🌍 WebUI на 15 языках, читается только выбранный.
- ✨ WebUI стал живее: индикаторы состояния «дышат», карточки появляются по очереди. На закрытой странице и при «удалить анимации» ничего не движется.
- 🍃 Меньше работы при загрузке и в WebUI: короче ожидания между монитором и демоном, легче команда статуса, карточка модуля не переписывается зря.
- 🪝 Обновлены движки хуков: часть riscv64 и YukiPLT.
- 🛠 Память показывается и на ядрах без `smaps_rollup`; установщик останавливается, если повреждённый ZIP не распаковал WebUI.

---
## v4.8

- 🔄 KernelSU/APatch: a changed root grant or umount setting reaches the next app start at once; the cached answers are dropped when the manager writes its policy file.
- 🧵 A module with C++ `thread_local` objects no longer aborts the app under the custom linker.
- 🛠 Hung companions are ended, helpers no longer inherit the control socket, a dead daemon is noticed at once, no false "failed" after an install without a reboot.
- 🔁 A restarted Zygote waits until the modules are rescanned; slow companions still arrive; only root and system may ask for a companion.
- 🪶 New installs: anonymized memory off, module code stays shared between apps. Updates keep your value.
- 🖥 WebUI: switched-on settings first in every group.

---

- 🔄 KernelSU/APatch: смена root-доступа или размонтирования действует со следующего запуска приложения; кэш ответов сбрасывается, когда менеджер записал свою политику.
- 🧵 Модуль с объектами C++ `thread_local` больше не роняет приложение на собственном компоновщике.
- 🛠 Зависшие компаньоны завершаются, их программы не наследуют управляющий сокет, упавший демон замечается сразу, нет ложной «ошибки» после установки без перезагрузки.
- 🔁 После перезапуска Zygote ждёт, пока модули перечитаны; медленный компаньон успевает ответить; запросить его могут только root и система.
- 🪶 Новая установка: анонимная память выключена, код модулей общий для приложений. При обновлении твоё значение сохраняется.
- 🖥 WebUI: включённые настройки первыми в каждой группе.

---
## v4.7

- 🫥 libzygisk's CFI-shadow marks are put back right before it unmaps itself, so no mark is left over address space where nothing is mapped.
- 🎲 Module memfds get a per-boot name; the maps scrub matches them by dev:inode.
- 🚫 An app on the exclusion list never loads a module, whatever `denylist_mode` says.
- ⚡ An app start reads `/proc/self/maps` twice in all instead of twice per module (CFI shadow looked up once per process, all module mappings in one pass).
- 🛠 Robustness: harmless seccomp trigger, fdsan across the fork, custom linker fixes, KernelSU driver fd `FD_CLOEXEC` + 16-byte `GET_INFO` + manager in any user, FP/SIMD registers kept across late remote calls.
- 🪪 spoof.prop rewrites only existing properties. Hook-engine regions are named like ART's JIT, the cover memfd fd is closed after covering.
- 🖥 WebUI: kernel hiding Auto/Off on the Device tab; the first install writes every concealment switch explicitly.

---

- 🫥 Отметки libzygisk в таблице CFI снимаются прямо перед его самовыгрузкой: над адресами, где ничего не загружено, отметок не остаётся.
- 🎲 memfd модулей получают имя, новое при каждой загрузке; очистка maps находит их по dev:inode.
- 🚫 Приложение из списка исключений никогда не загружает модули, что бы ни стояло в `denylist_mode`.
- ⚡ Запуск приложения читает `/proc/self/maps` два раза в сумме, а не два раза на модуль (таблица CFI ищется один раз за процесс, отображения всех модулей — за один проход).
- 🛠 Надёжность: безопасный триггер seccomp, fdsan через fork, исправления собственного компоновщика, fd драйвера KernelSU с `FD_CLOEXEC` + 16-байтный `GET_INFO` + менеджер в любом пользователе, регистры FP/SIMD сохраняются при поздних удалённых вызовах.
- 🪪 spoof.prop переписывает только существующие свойства. Области движков хуков названы как JIT ART, fd memfd-подложки закрывается после покрытия.
- 🖥 WebUI: скрытие ядром Авто/Выкл на вкладке «Устройство»; первая установка записывает все переключатели скрытия явно.

---
## v4.5 (development v4.9)

- 🔢 The daemon is started when the monitor starts, not when Zygote execs. A daemon forked at the Zygote's exec gets the pid right after it — three boots on the same phone read 5189/5191, 5149/5150 and 5166/5168 — and `kill(pid, 0)` answers `EPERM` for a live process and `ESRCH` for a dead one whatever its owner, so any app can find "a live process one or two pids after Zygote" without reading `/proc` at all. That is the number Zygisk Detector 1.3.7 prints as its candidate pid for Zygisk Next and for ReZygisk at once. Started with the monitor, the daemon's pid is allocated among the post-fs-data services instead.
- 🎲 When the daemon has to be created while a Zygote is already running (a replacement, a late load), `/proc/sys/kernel/ns_last_pid` is moved past a 2048-pid guard window plus a random tail first. Best effort: a kernel that refuses the write costs nothing.
- ⚡ A daemon that dies is replaced at once, within a budget of five restarts a minute. Until now the replacement waited for the next Zygote exec, and every app started in between spent up to four seconds in the injector's connect retries, inside its own ptrace stop — which is what "all apps open slowly" looks like from the outside.
- ⏱ The injector logs how long it held each process, in milliseconds, for both outcomes, so the cost of injection in app start-up time can be read off `logcat` instead of guessed.
- 🔄 A daemon started before the modules were mounted refreshes its module snapshot before the first injection, so starting it early cannot cost a module.

---

- 🔢 Демон запускается вместе с монитором, а не в момент exec Zygote. Демон, порождённый на exec Zygote, получает следующий за ним pid — три загрузки одного телефона дали 5189/5191, 5149/5150 и 5166/5168 — а `kill(pid, 0)` отвечает `EPERM` для живого процесса и `ESRCH` для мёртвого независимо от владельца, так что любое приложение находит «живой процесс через один-два pid после Zygote», вообще не читая `/proc`. Именно это число Zygisk Detector 1.3.7 показывает как кандидата сразу и для Zygisk Next, и для ReZygisk. Запущенный вместе с монитором, демон получает pid среди служб post-fs-data.
- 🎲 Если демон всё же приходится создавать при уже работающем Zygote (замена, поздняя загрузка), `/proc/sys/kernel/ns_last_pid` сначала сдвигается за окно в 2048 pid плюс случайный хвост. По возможности: ядро, которое запись не разрешает, ничего не стоит.
- ⚡ Умерший демон заменяется сразу, с лимитом в пять перезапусков в минуту. Раньше замена ждала следующего exec Zygote, и каждое приложение, запущенное в это время, тратило до четырёх секунд на повторы подключения внутри собственной ptrace-остановки — снаружи это выглядит как «все приложения долго открываются».
- ⏱ Инжектор пишет в лог, сколько миллисекунд он держал каждый процесс, при любом исходе: цену инъекции во времени запуска приложения теперь можно прочитать в `logcat`, а не угадывать.
- 🔄 Демон, запущенный до монтирования модулей, обновляет снимок списка модулей перед первой инъекцией, поэтому ранний старт не может стоить модуля.

---

## v4.5 (development v4.8)

- 🫥 Every mapping the custom linker makes carries a name: the image used to be the only executable region in an app's `/proc/<pid>/maps` with neither a file nor a name (read from a dump of `com.chunqiuzygiskdetector` on a OnePlus 12, 18.12.2026 — one such region in 3814 lines). Executable runs are named as ART names its JIT code cache, the rest as its data cache.
- 🧬 The `\177ELF` identification bytes are cleared in the mapping once the image is loaded, so reading four bytes at the start of a nameless region no longer finds an object nothing loaded from a file. `e_phoff`/`e_phnum` stay, so unwinding into module code still works.

---

- 🫥 Каждое отображение собственного компоновщика получает имя: раньше образ был единственной исполняемой областью в `/proc/<pid>/maps` приложения без файла и без имени (по дампу `com.chunqiuzygiskdetector` на OnePlus 12 от 18.12.2026 — одна такая область на 3814 строк). Исполняемые участки называются так же, как ART называет свой JIT-кэш кода, остальные — как его кэш данных.
- 🧬 Байты `\177ELF` в отображении стираются после загрузки образа: чтение четырёх байт в начале безымянной области больше не находит объект, который никто не загружал из файла. `e_phoff` и `e_phnum` остаются, поэтому раскрутка стека в коде модулей работает.

---

## v4.4

- 🧹 Unmount for excluded apps covers every mount under `/data/adb`, every `/adb` bind and every loop image mounted under `/data/adb` (metamodule images too), on KernelSU, APatch and Magisk; the clean namespace uses the same rule.
- 🔑 KernelSU `kernel_umount` is read before it is changed and the start-up choice (kernel with SUSFS, KriZygisk otherwise) is re-applied at the namespace cache, Zygote restart and system_server start.
- 🏷 The tracer's control socket is named `krizygisk_ctl_…`.
- 📱 ColorOS/OxygenOS: OnePlus props (safe resetprop) apply on a OnePlus whose vendor fields say OPPO or realme (was "conflicting", no writes); a plain OPPO/realme phone is still left alone.
- 🧾 Debug report: `system.txt` names the ColorOS/OxygenOS version, build id and brand/model.

---

- 🧹 Размонтирование для исключённых приложений охватывает все монтирования под `/data/adb`, все привязки `/adb` и все образы на loop под `/data/adb` (и образы метамодулей), на KernelSU, APatch и Magisk; чистое пространство имён использует то же правило.
- 🔑 `kernel_umount` в KernelSU сначала читается, а выбор при запуске (с SUSFS — ядро, иначе KriZygisk) применяется заново при сохранении пространства имён, перезапуске Zygote и старте system_server.
- 🏷 Управляющий сокет трассировщика называется `krizygisk_ctl_…`.
- 📱 ColorOS/OxygenOS: свойства OnePlus (безопасный resetprop) применяются на OnePlus, у которого в полях vendor указан OPPO или realme (раньше «conflicting» и ни одной записи); обычный OPPO/realme по-прежнему не трогается.
- 🧾 Отладочный отчёт: в `system.txt` есть версия ColorOS/OxygenOS, номер сборки и бренд/модель.

---

## v4.3

- 🧩 ZN in native services (opt-in `zn_services=1`, WebUI: Apps → Experimental): a Zygisk Next module whose `zn_modules.txt` names a native service loads into it too; the service's own Bionic is resolved remotely, the module is handed over by descriptor; Zygote, app_process and init are never treated as services.
- 🌉 Init bridge (opt-in `init_agent=1`, from the next boot): a small resident `libsys_bridge.so` in init reports watched execs over a socket instead of init being traced all boot; if it cannot be placed, init is traced as before. Not used with the KRILIKD exec gate.
- 🪪 spoof.prop (opt-in `spoof_props=1`): the editable property list is applied once per boot after boot completion, never in Safe mode; absent vendor keys are not created. The OnePlus profile is unchanged.
- 🖥 WebUI: "Restart app" follows the app's real processes and goes away once the app restarted; Experimental row on the Apps page, now with a spoof.prop switch; Russian and English only.
- 🫥 Hiding from detectors is in scope now (rule 26 changed): with anonymous memory the maps scrub also covers the module files of old kernels without memfd; the mountinfo fallback and USAP namespace caching leave the app's procfs ctimes untouched.
- 📦 With default settings v4.3 behaves like v4.2. Installed size grows by the new init bridge library and the tracer code for the new paths; the tracer itself got lighter (flat pid list instead of `std::set`, -0.9 to -1.4 KB). Details in the release notes.

---

- 🧩 ZN в нативных сервисах (по желанию `zn_services=1`, WebUI: Приложения → Экспериментальное): модуль Zygisk Next, чей `zn_modules.txt` называет нативный сервис, загружается и в него; Bionic сервиса находится удалённо, модуль передаётся дескриптором; Zygote, app_process и init сервисами не считаются.
- 🌉 Мост в init (по желанию `init_agent=1`, со следующей загрузки): маленький резидентный `libsys_bridge.so` в init сообщает через сокет об exec отслеживаемых программ вместо трассировки init всю загрузку; если мост не поставился, init трассируется как раньше. Со шлюзом exec KRILIKD не используется.
- 🪪 spoof.prop (по желанию `spoof_props=1`): редактируемый список свойств применяется раз за загрузку после её завершения, никогда в безопасном режиме; отсутствующие ключи производителей не создаются. Профиль OnePlus не изменился.
- 🖥 WebUI: «Перезапустите приложение» следит за реальными процессами и исчезает после перезапуска приложения; строка «Экспериментальное» на странице «Приложения», теперь и с переключателем spoof.prop; только русский и английский.
- 🫥 Скрытие от детекторов теперь в рамках проекта (правило №26 изменено): с анонимной памятью чистка maps охватывает и файлы модулей на старых ядрах без memfd; запасное чтение mountinfo и кэш пространств имён для USAP не трогают ctime procfs приложения.
- 📦 С настройками по умолчанию v4.3 ведёт себя как v4.2. Установленный размер растёт на библиотеку моста в init и код трассировщика для новых путей; сам трассировщик облегчён (плоский список процессов вместо `std::set`, минус 0,9–1,4 КБ). Подробности в заметках к релизу.

---

## v4.2

- 🛡 Installer: leftover folders are removed by name, never word by word (a folder with spaces in /data/adb could take a whole directory with it); an update of KriZygisk over itself is recognised again; a hot update is offered only over an earlier KriZygisk.
- 🧷 Boot guard: a safe or rival boot no longer leaves the previous boot's module, monitor and launch status behind; the rival check also knows `zygisknextsu`, ids in capitals or with CRLF, and `lib/<abi>/libzygisk.so`.
- 🍃 App starts: an app outside every module's scope starts without a daemon round trip (a skip map in shared memory; on any doubt the app asks the daemon as before); one launch in sixteen is timed instead of one in four; isolated processes no longer open a probe connection to the daemon; a module load failure is written once, not on every launch.
- 🩹 Daemon restart: Zygote, USAP processes included, no longer keeps reading the dead daemon's flag cache (DenyList, unmount, exclusions).
- ⚡ Boot scripts: fewer forks (one find for tombstones, safe mode through bootlib, no rm when there is nothing to remove).
- 🖥 WebUI: app switches wait for config.prop (a late status could erase the saved exclusion list on the first toggle); module flags on their own line, most severe first; diagnostics run one at a time; a slow report is not an error; Settings hero with hints, Device counters as cells, fewer shell calls when the page opens.
- 🗣 Action: the output is in Russian on a Russian system; Action and the WebUI show an App starts line (median, and how many sampled starts needed no daemon request).
- 📦 Release build: -g0 outside YukiPLT, no `.ARM.attributes`, -fno-plt on x86_64; the release ZIP no longer carries README.md (997 KB instead of 1,008 KB). Installed size against v4.1: arm64 +9,238 B, armeabi-v7a +8,326, x86_64 +3,742, riscv64 +8,646.

---

- 🛡 Установщик: остатки удаляются по имени, а не по словам (папка с пробелами в /data/adb могла унести целый каталог); обновление KriZygisk поверх себя снова распознаётся; горячее обновление предлагается только поверх прежнего KriZygisk.
- 🧷 Защита загрузки: безопасная загрузка или загрузка с конкурентом больше не оставляет статусы модулей, монитора и запусков от прошлой загрузки; проверка конкурентов знает `zygisknextsu`, id заглавными или с CRLF и `lib/<abi>/libzygisk.so`.
- 🍃 Запуск приложений: приложение вне scope всех модулей запускается без обмена с демоном (карта пропуска в общей памяти; при любом сомнении приложение спрашивает демона, как раньше); замеряется один запуск из шестнадцати, а не из четырёх; изолированные процессы не открывают пробное соединение с демоном; ошибка загрузки модуля пишется один раз, а не при каждом запуске.
- 🩹 Перезапуск демона: Zygote, включая процессы USAP, больше не читает кэш флагов умершего демона (DenyList, размонтирование, исключения).
- ⚡ Скрипты загрузки: меньше процессов (один find для tombstone, безопасный режим через bootlib, rm только когда есть что удалять).
- 🖥 WebUI: переключатели приложений ждут config.prop (поздний статус мог стереть сохранённый список исключений при первом нажатии); флаги модуля отдельной строкой, самые важные первыми; диагностика выполняется по очереди; медленный отчёт — не ошибка; шапка Настроек с подсказками, счётчики Устройства ячейками, меньше вызовов оболочки при открытии.
- 🗣 Action: вывод по-русски на русской системе; Action и WebUI показывают строку «Запуски» (медиана и сколько замеренных запусков обошлись без запроса к демону).
- 📦 Сборка релиза: -g0 вне YukiPLT, без `.ARM.attributes`, -fno-plt на x86_64; в ZIP больше нет README.md (997 КБ вместо 1 008 КБ). Установленный размер против v4.1: arm64 +9 238 Б, armeabi-v7a +8 326, x86_64 +3 742, riscv64 +8 646.

---

## v4.1

- 😴 Modules can ask to sleep: a module's own `zygisk/dormant` keeps its library out of apps from the next launch (Zygote and system_server unchanged); the WebUI shows "Sleeping at its own request", `modules.status` lists `dormant.<id>=1`. ASB uses it while none of its Zygisk features is on.
- 🍃 App starts: the shared per-app flag cache is no longer cleared every 64 launches (only on daemon start or a module change); `launch.status` is written for the first 4 samples, then once per 16, instead of every sample; new counters `ipc_total`, `status_writes` (launch.status) and `wakeups`, `ignored` (watcher.status).
- ⚡ Boot: post-mount, late-load, service and boot-completed load a small `bootlib.sh` instead of starting a shell that parses all of diagnostics.sh; the service stage no longer starts safe-resetprop before the boot completes only to write `waiting_boot`.
- 🧬 KRILIKD kernels: `/sys/kernel/krilikd/caps` is read once; a kernel that offers the exec gate without `/dev/krilikd_exec_gate` now gives `monitor_gate_fallback=no_node`; Kernel row and `kernel:` report line with the caps contract and EXECGATE.
- 📦 Installed size against v4.0.1: arm64 +3,713 B, armeabi-v7a +3,261, x86_64 +3,913, riscv64 +3,473 (baseline refreshed with KZ_SIZE_ALLOW_GROWTH).

---

- 😴 Модуль может попросить сон: `zygisk/dormant` в его собственной папке со следующего запуска не пускает его библиотеку в приложения (Zygote и system_server без изменений); WebUI показывает «Спит по просьбе модуля», в `modules.status` — `dormant.<id>=1`. ASB пользуется этим, пока ни одна его Zygisk-функция не включена.
- 🍃 Запуск приложений: общий кэш флагов больше не сбрасывается каждые 64 запуска (только при старте демона и смене модулей); `launch.status` пишется на первых 4 замерах, затем раз в 16, а не на каждом; новые счётчики `ipc_total`, `status_writes` (launch.status) и `wakeups`, `ignored` (watcher.status).
- ⚡ Загрузка: post-mount, late-load, service и boot-completed подключают маленький `bootlib.sh`, а не запускают оболочку, разбирающую весь diagnostics.sh; этап service не запускает safe-resetprop до конца загрузки ради одной записи `waiting_boot`.
- 🧬 Ядра KRILIKD: `/sys/kernel/krilikd/caps` читается один раз; ядро с exec gate, но без `/dev/krilikd_exec_gate` даёт `monitor_gate_fallback=no_node`; строка ядра и строка `kernel:` в отчёте с контрактом caps и EXECGATE.
- 📦 Установленный размер против v4.0.1: arm64 +3 713 Б, armeabi-v7a +3 261, x86_64 +3 913, riscv64 +3 473 (базовая линия обновлена через KZ_SIZE_ALLOW_GROWTH).

---

## v4.0.1

- ⚡ Boot: the blocking post-fs-data step reads its files with the shell itself and hashes a Zygisk module again only when its version, ctime or size changed: 16 external commands instead of 102 on the second boot of a 20-module test set, no `sha256sum` at all.
- 🍃 Each app: Zygote's maps cache keeps only the hooked libraries once the hooks are set (51 lines down to 5 in the host test), and every app restores Zygote's JNI natives directly instead of through reflection; Zygote's natives are looked up as static first, so ART throws no `NoSuchMethodError` per method at boot. A failed restore keeps libzygisk loaded instead of unloading code still in use.
- 🧰 Kernels without `memfd_create` (before 3.17): modules load again, from an unlinked file in the work directory, passed read-only (idea of ZNNext `65fbc29`). Host test with the syscall answering `ENOSYS`.
- 🛡 `sanitize_fds` stops on a `NULL` array copy (out of memory) instead of crashing in the app (after YukiZygisk `4f9dfea`).
- ⏱ Boot timeline in the Action status: how long post-fs-data blocked the boot, when Zygote was injected and when the boot completed (`boot_timeline.status`, `monitor_zygote_injected_ms`).
- 📊 Memory estimate per module: writable pages of each Zygisk module (`mem.<id>` in modules.status, the whole image with `anonymous_memory=1`), shown in the WebUI as `~N KB` for a loaded module.
- 🔭 Upstream review moved to ZNNext `65fbc29`; what was left out and why: UPSTREAM.md.
- 📦 Installed size against v3.9: arm64 +4,560 B, armeabi-v7a +5,068, x86_64 +4,800, riscv64 +4,304 (baseline refreshed with KZ_SIZE_ALLOW_GROWTH).
- 🩹 v4.0.1: the Boot row of the Action status was empty with busybox awk (the root manager's awk on the phone); the host test of the fuzz harness links again.

---

- ⚡ Загрузка: блокирующий шаг post-fs-data читает файлы средствами самой оболочки и пересчитывает хэш Zygisk-модуля только при смене версии, ctime или размера: 16 внешних команд вместо 102 на второй загрузке тестового набора из 20 модулей, без единого `sha256sum`.
- 🍃 Каждое приложение: кэш карты памяти Zygote после установки хуков хранит только библиотеки с хуками (51 строка → 5 в host-тесте), а нативные методы Zygote восстанавливаются напрямую, без рефлексии; при загрузке они сначала ищутся как статические, и ART не бросает `NoSuchMethodError` на каждый метод. Если восстановление не удалось, libzygisk остаётся загруженной, а не выгружает код, который ещё используется.
- 🧰 Ядра без `memfd_create` (до 3.17): модули снова загружаются — из удалённого файла в рабочей папке, только для чтения (идея ZNNext `65fbc29`). Host-тест с системным вызовом, отвечающим `ENOSYS`.
- 🛡 `sanitize_fds` останавливается на копии массива `NULL` (нехватка памяти), а не падает в приложении (по мотивам YukiZygisk `4f9dfea`).
- ⏱ Таймлайн загрузки в статусе Action: сколько post-fs-data задерживал загрузку, когда внедрена Zygote и когда загрузка завершилась (`boot_timeline.status`, `monitor_zygote_injected_ms`).
- 📊 Оценка памяти каждого модуля: записываемые страницы Zygisk-модуля (`mem.<id>` в modules.status, весь образ при `anonymous_memory=1`), в WebUI — `~N КБ` у загруженного модуля.
- 🔭 Сверка с апстримами доведена до ZNNext `65fbc29`; что не взято и почему — в UPSTREAM.md.
- 📦 Установленный размер против v3.9: arm64 +4 560 Б, armeabi-v7a +5 068, x86_64 +4 800, riscv64 +4 304 (базовая линия обновлена через KZ_SIZE_ALLOW_GROWTH).
- 🩹 v4.0.1: строка «Загрузка» в статусе Action была пустой с busybox awk (им пользуется root-менеджер на телефоне); fuzz-сборка в CI снова линкуется.

---

## v3.9

- 🛡 A module that throws a C++ exception out of one of its callbacks no longer takes Zygote or the app down with it. Every call into a module (Zygisk entry and pre/post specialize, ZN `onModuleLoaded`, HyperOS `onAppSpecialized`) now goes through one small boundary that catches it: the module is logged, gets no more callbacks in that process and is left loaded; a Zygisk entry that threw shows as rejected. Covers modules loaded by KriZygisk's own linker (the normal case), on every ABI but riscv64. Host test `module_boundary_host`.
- ⚡ Zygote start: the injector reads the stopped Zygote's memory map once less (the extra read was never used), 0.1-0.7 ms less while Zygote waits.
- 🔭 Upstream review moved to YukiZygisk `d80f608` and ZNNext `c23132d`; NeoZygisk #178 needs nothing here (the hot install never restarts Zygote). What was left out and why: UPSTREAM.md.
- 📦 Installed size against v3.8: arm64 +976 B, armeabi-v7a +896, x86_64 +1008, riscv64 +288 (baseline refreshed with KZ_SIZE_ALLOW_GROWTH).

---

- 🛡 Модуль, выбросивший исключение C++ из своего обработчика, больше не роняет Zygote или приложение. Все вызовы модуля (вход Zygisk и pre/post specialize, ZN `onModuleLoaded`, HyperOS `onAppSpecialized`) идут через одну маленькую границу, которая его ловит: модуль пишется в лог, в этом процессе больше не вызывается и остаётся загруженным; вход Zygisk, выбросивший исключение, показывается как отклонённый. Работает для модулей, загруженных собственным линкером KriZygisk (обычный случай), на всех ABI, кроме riscv64. Host-тест `module_boundary_host`.
- ⚡ Запуск Zygote: инжектор на одно чтение карты памяти остановленной Zygote меньше (лишнее чтение не использовалось), Zygote ждёт на 0,1–0,7 мс меньше.
- 🔭 Сверка с апстримами доведена до YukiZygisk `d80f608` и ZNNext `c23132d`; NeoZygisk #178 здесь ничего не требует (горячая установка никогда не перезапускает Zygote). Что не взято и почему — в UPSTREAM.md.
- 📦 Установленный размер против v3.8: arm64 +976 Б, armeabi-v7a +896, x86_64 +1008, riscv64 +288 (базовая линия обновлена через KZ_SIZE_ALLOW_GROWTH).

---

## v3.8

- 🧹 DenyList and excluded apps get late module mounts removed too. Zygote's "clean" verdict holds for the whole boot, so a module that mounts over the system later (LSPosed's dex2oat wrappers) stayed visible to them. After `unshare(CLONE_NEWNS)` the app's own namespace is made slave (`MS_SLAVE|MS_REC`, so nothing propagates back to Zygote) and the module mounts still found are detached there. Skipped where the kernel already unmounts for the root manager.
- 🛡 From ZNNext `79b66cd`: `pltHook` refuses a misaligned `original` pointer instead of faulting inside Zygote (an atomic store on arm64 needs alignment).
- 🛡 After ZNNext `bf59686`: `inlineUnhook` from a library that owns none of the target's hooks no longer removes another module's hook; a caller that cannot be identified keeps the old behaviour. Host test `api_guards` in `zn_hook_host`.
- 🧭 Installer: ZNNext (id `zygisknextsu`) is a Zygisk implementation; enabled next to KriZygisk it stops the install, nothing of it is changed.
- 🧰 A kernel without `memfd_create` (before 3.17) no longer stops the daemon; the flag cache is off and apps ask over the socket.
- 🔭 Upstream review moved to ReZygisk `d856648`, YukiZygisk `435e59f`, NeoZygisk `cc0bbba`; ZNNext added to the weekly watch.
- 📦 Installed size against v3.7: arm64 +663 B, armeabi-v7a +515, x86_64 +631, riscv64 +567 (baseline refreshed with KZ_SIZE_ALLOW_GROWTH).

---

- 🧹 У приложений из DenyList и исключений теперь убираются и поздние монтирования модулей. Вердикт «Zygote чистая» держится всю загрузку, и модуль, смонтированный поверх системы позже (обёртки dex2oat у LSPosed), оставался им виден. После `unshare(CLONE_NEWNS)` собственное пространство приложения делается slave (`MS_SLAVE|MS_REC`, в Zygote ничего не уходит), и найденные монтирования модулей снимаются там. Пропускается, если ядро уже размонтирует для root-менеджера.
- 🛡 Из ZNNext `79b66cd`: `pltHook` отказывает при невыровненном указателе `original`, а не падает внутри Zygote (атомарная запись на arm64 требует выравнивания).
- 🛡 По мотивам ZNNext `bf59686`: `inlineUnhook` из библиотеки, которой не принадлежит ни один хук цели, больше не снимает хук другого модуля; если вызывающего определить нельзя, поведение прежнее. Host-тест `api_guards` в `zn_hook_host`.
- 🧭 Установщик: ZNNext (id `zygisknextsu`) считается реализацией Zygisk; включённый рядом с KriZygisk он останавливает установку, в нём ничего не меняется.
- 🧰 Ядро без `memfd_create` (до 3.17) больше не останавливает демон; кэш флагов выключается, приложения спрашивают через сокет.
- 🔭 Сверка с апстримами доведена до ReZygisk `d856648`, YukiZygisk `435e59f`, NeoZygisk `cc0bbba`; ZNNext добавлен в еженедельное наблюдение.
- 📦 Установленный размер против v3.7: arm64 +663 Б, armeabi-v7a +515, x86_64 +631, riscv64 +567 (базовая линия обновлена через KZ_SIZE_ALLOW_GROWTH).

---

## v3.7

- 🤖 40 Pixel 8 OTAs read from their payloads (`sysimg_sigs.py --ota`, system partition only, SHA-256 checked): Android 17 Betas (CP21), 17 stable March–August (CP1A/CP2A), QPR1 Beta 1–9 + stable (CP31/CP3A), QPR2 Beta 1–7.1 + stable (CP41/CP4A), QPR3 Beta 1–5.1 (DP11), Android 18 Beta 1 `DP21.261120.006`; all sigs known (the third int since QPR2 Beta 2), all natives present, 120 rows in `platforms.txt`. Their linker64 has no `ProtectedDataGuard` destructor (inlined): `solist.hpp` falls back to `ref_count_` + `protect_data(PROT_READ)`; host test `linker_guard_host`. CI `framework-sigs`: weekly, newest OTA builds and the CANARY ps16k emulator image, native symbol checks.
- 🧩 Per-app module scope (`scope.prop` / `scope.auto`, app id = uid % 100000, READ_MODULES_UID), hot enable without reboot, load cost per module (REPORT_MODULE_LOADS2, EMA in modules.status), `events.log` (32 KB cap), trial run, integrity (SHA-256 per ABI), culprit search, `diagnostics.sh selftest`; WebUI sheets RU/EN.
- 🖥 WebUI: the Apps tab fits one screen with the CI machine's fonts too (shorter culprit-search button and unmount hint).
- 📱 ColorOS/OxygenOS 17: dual apps (user 999) follow the app's scope (e2e test); the scope files are read once per request instead of once per module.
- 📦 Installed size against v3.6: arm64 +13,631 B, armeabi-v7a +12,951, x86_64 +13,903, riscv64 +12,959 (baseline refreshed with KZ_SIZE_ALLOW_GROWTH).

---

- 🤖 40 OTA для Pixel 8 прочитаны из их payload (`sysimg_sigs.py --ota`, только системный раздел, сверка SHA-256): беты Android 17 (CP21), 17 стабильная март–август (CP1A/CP2A), QPR1 Beta 1–9 + стабильные (CP31/CP3A), QPR2 Beta 1–7.1 + стабильные (CP41/CP4A), QPR3 Beta 1–5.1 (DP11), Android 18 Beta 1 `DP21.261120.006`; все сигнатуры известны (третий int с QPR2 Beta 2), все нативные символы на месте, 120 строк в `platforms.txt`. В их linker64 нет деструктора `ProtectedDataGuard` (встроен): `solist.hpp` делает `ref_count_` + `protect_data(PROT_READ)`; host-тест `linker_guard_host`. CI `framework-sigs`: раз в неделю, новейшие OTA-сборки и CANARY-образ эмулятора ps16k, проверка нативных символов.
- 🧩 Модули по приложениям (`scope.prop` / `scope.auto`, app id = uid % 100000, READ_MODULES_UID), включение без перезагрузки, цена загрузки модуля (REPORT_MODULE_LOADS2, EMA в modules.status), `events.log` (до 32 КБ), пробный запуск, целостность (SHA-256 по ABI), поиск виновника, `diagnostics.sh selftest`; листы WebUI RU/EN.
- 🖥 WebUI: вкладка «Приложения» помещается на экран и со шрифтами машины CI (короче кнопка поиска виновника и подсказка о размонтировании).
- 📱 ColorOS/OxygenOS 17: клоны приложений (пользователь 999) следуют выбору приложения (e2e-тест); файлы выбора читаются один раз на запрос, а не для каждого модуля.
- 📦 Установленный размер против v3.6: arm64 +13 631 Б, armeabi-v7a +12 951, x86_64 +13 903, riscv64 +12 959 (базовая линия обновлена через KZ_SIZE_ALLOW_GROWTH).

---

## v3.6

- 📱 GrapheneOS 17 QPR2: Zygote table variant `grapheneos_17_qpr2` for `nativeForkAndSpecialize` and `nativeSpecializeAppProcess` (`[J` extra args first, then uid and `cgroupUid`); v3.5 had no matching entry, so apps there started without KriZygisk. Rows from `Zygote.java` of the `17-qpr2` branch in `platforms.txt` (issue #3).
- 🔎 A running process is a Zygote only by its exact `argv[0]` (`zygote`, `zygote64`, `zygote32`, `zygote_secondary`), not by the `zygote` prefix (`ptracer/zygote_name.hpp`); host test in `gate_idle_host`.
- 📦 Installed size against v3.5: arm64 −560 B (572,476), armeabi-v7a −936, x86_64 −48, riscv64 −81,552 (437,652). riscv64: rv64hook's trampoline template built aligned to 16 instead of 64 KiB (it is copied before use; same bytes), no `.riscv.attributes`. All ABIs: Zygote JNI signatures packed (`*` = `Ljava/lang/String;`) and unpacked on the stack while hooking; `jni_sigs_host` checks every one.

---

- 📱 GrapheneOS 17 QPR2: вариант таблицы Zygote `grapheneos_17_qpr2` для `nativeForkAndSpecialize` и `nativeSpecializeAppProcess` (сначала `[J`, затем uid и `cgroupUid`); в v3.5 подходящей строки не было, и приложения там запускались без KriZygisk. Строки из `Zygote.java` ветки `17-qpr2` в `platforms.txt` (issue #3).
- 🔎 Работающий процесс считается Zygote только по точному `argv[0]` (`zygote`, `zygote64`, `zygote32`, `zygote_secondary`), а не по префиксу `zygote` (`ptracer/zygote_name.hpp`); host-тест в `gate_idle_host`.
- 📦 Установленный размер против v3.5: arm64 −560 Б (572 476), armeabi-v7a −936, x86_64 −48, riscv64 −81 552 (437 652). riscv64: шаблон трамплина rv64hook собирается с выравниванием 16 вместо 64 КиБ (перед использованием он копируется; байты те же), без `.riscv.attributes`. Все ABI: JNI-сигнатуры Zygote упакованы (`*` = `Ljava/lang/String;`) и распаковываются на стеке на время установки хуков; `jni_sigs_host` проверяет каждую.

---

## v3.5

- 🧩 Rejected modules say why: `rejected_api` (Zygisk API version outside 1–5), `rejected_unregistered` (the entry returned without registerModule), `rejected_incomplete` (NULL impl or specialize callback, as in a module made only for another Zygisk such as ReZygisk). WebUI badge per cause and a banner line, an Action/diagnostics note: probably made for another Zygisk or API version, update it or ask its author. The check is not relaxed; a plain `rejected` from older loaders stays, unknown codes are left out.
- 🧪 Host test `module_verdict_host` (C++ and C, ASan/UBSan); zygiskd tests map each code and report it end to end; diagnostics and WebUI cases in RU/EN.
- 📱 16 KB page devices: a 4 KB-aligned ZN module that inline-hooks its own code no longer bootloops Zygote. DobbyHook makes the target page r-x and the code patch (`quiesce.cpp` `write_code`) reset it to r-x too, and on 16 KB pages that page also holds the module's .data/.bss; `write_code` and `ScopedTarget` now give each page its own r/w/x back (from /proc/self/maps). Host test in `quiesce_host`; found by the new API 37.2 (16 KB) emulator run.
- 📱 16 KB page devices: the companion of a 4 KB-aligned module loads. Bionic refuses such a library on a 16 KB page kernel unless its app compat is on; the companion's dlopen now turns it on first (`__loader_android_set_16kb_appcompat_mode`, looked up with dlsym, Android 16+), only when the page size is 16 KB. 4 KB pages unchanged. Host test in `zygiskd_host`.
- 🤖 CI: emulator e2e on API 37.0 and 37.2 (16 KB pages), experimental like 36; the e2e fails on a Zygote JNI entry point with no table row. Framework signatures read 37.1/37.2 (16 KB page images); rows added to `platforms.txt`; the image reader no longer breaks on Python 3.14.
- 📦 Installed size against v3.4: arm64 −4,862 B (573,036), armeabi-v7a −4,202, x86_64 −5,150, riscv64 −3,646 (the 16 KB fixes included); PLOGE goes through one function (`kz_ploge`) instead of repeating its suffix, errno read and strerror at ~130 call sites, same log lines.

---

- 🧩 Отклонённый модуль объясняет почему: `rejected_api` (версия Zygisk API вне 1–5), `rejected_unregistered` (точка входа вернулась без registerModule), `rejected_incomplete` (пустой impl или колбэк, как у модуля только для другого Zygisk, например ReZygisk). В WebUI метка с причиной и строка-баннер, в Action/диагностике заметка: вероятно, модуль для другого Zygisk или версии API — обновите его или спросите автора. Проверка не ослаблена; простое `rejected` от старых загрузчиков остаётся, неизвестные коды пропускаются.
- 🧪 Host-тест `module_verdict_host` (C++ и C, ASan/UBSan); тесты zygiskd проверяют каждый код и его отчёт целиком; случаи в diagnostics и WebUI на RU/EN.
- 📱 Устройства со страницами 16 КБ: ZN-модуль с выравниванием 4 КБ, ставящий inline-хук на свой код, больше не уводит Zygote в бутлуп. DobbyHook переводит страницу цели в r-x, и запись в код (`quiesce.cpp` `write_code`) тоже возвращала ей r-x, а на страницах 16 КБ на ней же лежат .data/.bss модуля; теперь `write_code` и `ScopedTarget` возвращают каждой странице её r/w/x (из /proc/self/maps). Host-тест в `quiesce_host`; найдено новым прогоном эмулятора API 37.2 (16 КБ).
- 📱 Устройства со страницами 16 КБ: компаньон модуля с выравниванием 4 КБ загружается. Bionic не грузит такую библиотеку на ядре со страницами 16 КБ без режима совместимости; dlopen компаньона теперь сначала включает его (`__loader_android_set_16kb_appcompat_mode` через dlsym, Android 16+), только при размере страницы 16 КБ. На страницах 4 КБ без изменений. Host-тест в `zygiskd_host`.
- 🤖 CI: e2e на эмуляторе API 37.0 и 37.2 (страницы 16 КБ), экспериментально, как 36; e2e падает, если у точки входа JNI Zygote нет строки в таблице. Framework signatures читает 37.1/37.2 (образы 16 КБ); строки добавлены в `platforms.txt`; чтение образов больше не ломается на Python 3.14.
- 📦 Установленный размер против v3.4: arm64 −4 862 Б (573 036), armeabi-v7a −4 202, x86_64 −5 150, riscv64 −3 646 (исправления для 16 КБ учтены); PLOGE идёт через одну функцию (`kz_ploge`), а не повторяет суффикс, чтение errno и strerror в ~130 местах; строки лога те же.

---

## v3.4

- 🚪 KRILIKD exec gate: disarmed once the Zygote is injected (the monitor watches that Zygote by pidfd) and armed again when it exits, before init restarts it, so later execs are no longer held and counted. The monitor checks the gate's protocol version first; a gate it does not understand is left alone, init is traced instead and `monitor_gate_fallback` (`protocol`, `open`, `refused`) says why.
- 🧩 Exec gate as a kernel module for stock GKI, by hand only (off by default): `diagnostics.sh guard` loads `krilikd_exec_gate-<kmi>.ko` from `/data/adb/krizygisk/exec_gate/` once per boot, never next to an existing gate, never again after a boot that loaded it and did not complete; any error keeps init tracing, `exec_gate_lkm` says why. Built for android14-6.1, android15-6.6, android16-6.12 (android13-5.15 does not build in CI yet); not tested on a phone yet. The `.ko` is never in the ZIP. customize.sh and verify.sh ship without comment lines.
- 🛡 Rearm: the service stage's safety-net rearm could start a second injector on a Zygote that was still being injected; ZN modules were then not loaded on that boot, or libzygisk was loaded twice. A Zygote that is stopped or traced is now left alone, a live injector re-checks under its own stop, and a failed live attach sends no signal (host test `rearm-race`). A partial set of Zygote hooks is rolled back.
- 🧪 Emulator e2e in CI on every build (Android 11, 13, 14, 15 required; 9 and 16 experimental) with Magisk and three test modules that are never shipped: Zygote injected, Zygisk API, ZN inline and PLT hooks, DenyList, exclude_apps. A host test runs the real ptrace monitor against a fake init and Zygote.
- 🧰 `diagnostics.sh sigs`: the Zygote's JNI signatures read from the phone's `framework.jar`, each marked known or not; `zygote-sigs.txt` in the report.
- 🔏 Release texts show `gh attestation verify`; the upstream watch lists releases of the open upstreams too. Other modules' scripts that KriZygisk starts run under the root manager's busybox. Not yet: ZN modules for native services other than Zygote.
- 🎚 `zygisk_only=1` (WebUI, Apps page; off by default): an empty ZN plan for every process started afterwards, so no ZN module, hook or companion; Zygisk modules unchanged. Emulator-tested.
- ⏱ `launch.status` (schema 1): KriZygisk's own µs per app start before specializing, one start in four sampled, median/p90/max over the last 64; the emulator e2e job fails above a generous budget (median 250 ms, p90 1 s). `docs/perf`: results template with spreads, owner instruction in Russian, kz_compare.py by provider and settings, why the anonymous-memory and custom-linker defaults stay (K14).
- 📄 `diagnostics.sh json`: every status file as one JSON document (`schema` 1, boot id/time, per-file `_mtime`), kept as `status.json`; the `*.status` files are unchanged.
- 🔒 sepolicy: Zygote on `proc`/`nsfs` files narrowed to `getattr open read` (e2e checks for denials). CI: libFuzzer/ASan targets for the daemon protocol, config.prop, module.prop and ELF; the release built twice in two directories and compared byte for byte (`-ffile-prefix-map` for zygiskd's debug info, which fed its build id).
- 🔭 Platform watch (weekly): Zygote.java of AOSP release branches, GrapheneOS and LineageOS against `platforms.txt`, an issue with the workflow's own token. Framework signatures (monthly/manual): `tools/framework_sigs/sysimg_sigs.py` reads them from `framework.jar` in Google's public emulator images (download size and SHA-1 verified; GPT, dynamic partitions, ext4); android-36 and android-37.0 google_apis x86_64 added to `platforms.txt` from such a run.
- 📋 README: "Checked on" with recorded runs only; no size or speed ranking without a measurement. `.github`: SECURITY, SUPPORT, CONTRIBUTING, CODE_OF_CONDUCT, pull request template (not in the ZIP). Release notes get a "Works with" footer (kernel, ASB, Zygisk topic, log → bot → issue).
- 📦 Installed size against v3.3: arm64 −1,555 B, armeabi-v7a −1,531, x86_64 −3,331, riscv64 −1,339 (zygiskd string tables, WebUI toggles from one table, CSS custom properties, one loop in the stage scripts).

---

- 🚪 Exec gate KRILIKD: выключается, когда Zygote внедрён (монитор следит за этим Zygote через pidfd), и включается снова при его завершении, до перезапуска init, поэтому следующие exec больше не задерживаются и не считаются. Монитор сначала проверяет версию протокола gate; непонятный gate не трогается, вместо него трассируется init, а `monitor_gate_fallback` (`protocol`, `open`, `refused`) объясняет причину.
- 🧩 Exec gate как модуль ядра для стоковых GKI, только вручную (по умолчанию выключен): `diagnostics.sh guard` грузит `krilikd_exec_gate-<kmi>.ko` из `/data/adb/krizygisk/exec_gate/` не больше раза за загрузку, никогда рядом с существующим gate и никогда снова после загрузки, которая его загрузила и не завершилась; при любой ошибке остаётся трассировка init, `exec_gate_lkm` объясняет причину. Собран для android14-6.1, android15-6.6, android16-6.12 (android13-5.15 в CI пока не собирается); на телефонах ещё не проверялся. `.ko` никогда не попадает в ZIP. customize.sh и verify.sh в ZIP без строк-комментариев.
- 🛡 Rearm: страховочный rearm стадии service мог запустить второй инжектор на Zygote, который ещё внедрялся; тогда ZN-модули в этой загрузке не загружались или libzygisk загружалась дважды. Теперь остановленный или трассируемый Zygote не трогается, живой инжектор перепроверяет под своей остановкой, а неудачное подключение не шлёт сигналов (host-тест `rearm-race`). Неполный набор хуков Zygote откатывается.
- 🧪 E2e на эмуляторе в CI для каждой сборки (обязательно Android 11, 13, 14, 15; 9 и 16 экспериментально) с Magisk и тремя тестовыми модулями, которые не попадают в релиз: Zygote внедрён, Zygisk API, inline- и PLT-хуки ZN, DenyList, exclude_apps. Host-тест запускает настоящий ptrace-монитор против поддельных init и Zygote.
- 🧰 `diagnostics.sh sigs`: JNI-сигнатуры Zygote из `framework.jar` телефона, у каждой отметка, известна ли она; `zygote-sigs.txt` в отчёте.
- 🔏 В тексте релизов есть `gh attestation verify`; обзор upstream показывает и релизы открытых upstream. Скрипты других модулей, которые запускает KriZygisk, выполняются в busybox root-менеджера. Пока нет: ZN-модули для нативных служб, кроме Zygote.
- 🎚 `zygisk_only=1` (WebUI, страница приложений; по умолчанию выключено): пустой план ZN для всех процессов, запущенных после включения, — ни ZN-модулей, ни их хуков, ни компаньонов; модули Zygisk не затронуты. Проверено на эмуляторе.
- ⏱ `launch.status` (schema 1): мкс самого KriZygisk на запуск приложения до специализации, замеряется каждый четвёртый запуск, медиана/p90/максимум по последним 64; e2e на эмуляторе падает выше щедрого бюджета (медиана 250 мс, p90 1 с). `docs/perf`: шаблон результатов с разбросом, инструкция владельцу на русском, kz_compare.py по провайдерам и настройкам, почему значения анонимной памяти и собственного компоновщика по умолчанию остаются (K14).
- 📄 `diagnostics.sh json`: все файлы статуса одним JSON-документом (`schema` 1, id/время загрузки, `_mtime` каждого файла), копия в `status.json`; файлы `*.status` не меняются.
- 🔒 sepolicy: права Zygote на файлы `proc`/`nsfs` сужены до `getattr open read` (e2e ищет отказы). CI: цели libFuzzer/ASan для протокола демона, config.prop, module.prop и ELF; релиз собирается дважды в двух каталогах и сравнивается байт в байт (`-ffile-prefix-map` для отладочной информации zygiskd, от которой зависел build id).
- 🔭 Наблюдение за платформами (раз в неделю): Zygote.java веток релизов AOSP, GrapheneOS и LineageOS против `platforms.txt`, задача — собственным токеном workflow. Сигнатуры framework (раз в месяц/вручную): `tools/framework_sigs/sysimg_sigs.py` читает их из `framework.jar` публичных образов эмулятора Google (размер и SHA-1 загрузки проверяются; GPT, динамические разделы, ext4); android-36 и android-37.0 google_apis x86_64 добавлены в `platforms.txt` по такому запуску.
- 📋 README: «Где проверено» — только записанные запуски; никаких рейтингов размера или скорости без замера. `.github`: SECURITY, SUPPORT, CONTRIBUTING, CODE_OF_CONDUCT, шаблон pull request (не в ZIP). К заметкам релиза добавляется подвал «Works with» (ядро, ASB, тема Zygisk, лог → бот → задача).
- 📦 Установленный размер против v3.3: arm64 −1 555 Б, armeabi-v7a −1 531, x86_64 −3 331, riscv64 −1 339 (таблицы строк в zygiskd, переключатели WebUI из одной таблицы, custom properties в CSS, один цикл в скриптах стадий).

---

## v3.3

- 🛰 Status contract: `monitor_mode` (how Zygote is caught this boot: `exec_gate`, `ptrace_init`, `ptrace_init_detached`, `ptrace_init_after_gate_safemode`) is documented for other tools. With the KRILIKD exec gate `monitor_status` keeps saying `tracing` although init is not traced, so ASB's report showed "tracing" on a phone whose kernel catches Zygote. A host test keeps the README rows in step with the values the monitor writes. Nothing installed changes.
- 🌉 WebUI bridge: a command is sent once. When the manager's callback had not come within 1.2 s, the bridge sent the same command again as `exec(cmd)` and read the string that call returns as empty output, so a slow command (the app list, the report) could run twice and come back empty on KernelSU and APatch. Now the callback, a Promise or an output returned at once is taken as the answer, and no answer within 30 s ends as code 124 (`timeout`). Tests with a 2 s callback, a timeout and a synchronous string.
- 🧬 32-bit apps: KriZygisk installs the primary ABI only, so on a phone that also runs a 32-bit Zygote (or Tango's arm32 translator) those apps run without modules. The monitor now writes `zygote_32_status=unsupported` when it sees one start (ptrace mode), and where `ro.product.cpu.abilist32` is set the WebUI says "32-bit apps without modules" in place of "every component is injected", and the Action has the same line. No 32-bit payload is added.
- 📋 WebUI, Device: "Copy information" puts the Action text (`diagnostics.sh status`) in the clipboard; an error toast where the clipboard is refused. That text carries no exclusion list and reads no serial, IMEI, account or network identifier (host test).
- 🐾 MeowZygisk: the installer names it (it keeps ReZygisk's id `rezygisk`) and says that MeowZygisk marks KriZygisk (`zygisksu`) for removal each time it is installed or updated; KriZygisk still stops and changes nothing. README: MeowZygisk in the comparison table and an install warning; `docs/perf`: how to measure it with the label `meowzygisk`.
- 📦 Installed size down on every ABI (arm64 579 562 → 579 465 B, 157 blocks), WebUI labels come only from the translation tables.

---

- 🛰 Контракт статуса: `monitor_mode` (как в этой загрузке ловится Zygote: `exec_gate`, `ptrace_init`, `ptrace_init_detached`, `ptrace_init_after_gate_safemode`) описан для других программ. С exec gate ядра KRILIKD `monitor_status` по-прежнему говорит `tracing`, хотя init не трассируется, поэтому отчёт ASB показывал «tracing» на телефоне, где Zygote ловит ядро. Host-тест следит, чтобы строки README совпадали со значениями, которые пишет монитор. Установленные файлы не меняются.
- 🌉 Мост WebUI: команда отправляется один раз. Если колбэк менеджера не приходил за 1,2 с, мост отправлял ту же команду ещё раз как `exec(cmd)` и читал строку, которую возвращает этот вызов, как пустой вывод; долгая команда (список приложений, отчёт) на KernelSU и APatch могла выполниться дважды и вернуться пустой. Теперь ответом считается колбэк, Promise или сразу возвращённый вывод, а без ответа за 30 с команда завершается с кодом 124 (`timeout`). Тесты: колбэк через 2 с, таймаут, синхронная строка.
- 🧬 32-bit приложения: KriZygisk ставит только основной ABI, поэтому на телефоне, где есть и 32-bit Zygote (или arm32-транслятор Tango), эти приложения работают без модулей. Монитор теперь пишет `zygote_32_status=unsupported`, когда видит его запуск (режим ptrace), а где задан `ro.product.cpu.abilist32`, WebUI пишет «32-bit приложения без модулей» вместо «все компоненты внедрены», и «Действие» показывает ту же строку. 32-bit payload не добавлен.
- 📋 WebUI, «Устройство»: «Скопировать сведения» кладёт текст «Действия» (`diagnostics.sh status`) в буфер обмена; если буфер недоступен — сообщение об ошибке. В этом тексте нет списка исключений, и он не читает серийный номер, IMEI, аккаунты и сетевые идентификаторы (host-тест).
- 🐾 MeowZygisk: установщик называет его (у него id ReZygisk, `rezygisk`) и объясняет, что MeowZygisk при каждой своей установке или обновлении помечает KriZygisk (`zygisksu`) на удаление; KriZygisk по-прежнему останавливается и ничего не меняет. README: MeowZygisk в таблице сравнения и предупреждение при установке; `docs/perf`: как измерить его с меткой `meowzygisk`.
- 📦 Установленный размер меньше на всех ABI (arm64 579 562 → 579 465 Б, 157 блоков); подписи WebUI берутся только из таблиц перевода.

---

## v3.2

- 🧭 Installing over another Zygisk implementation: the installer stops (nothing changed) when one would run next to KriZygisk after the reboot: an enabled ReZygisk/BreZygisk, YukiZygisk, OnyxZygisk or any module that ships a Zygisk daemon, injector or `libzygisk.so`, one installed and waiting for a reboot, or Magisk's own Zygisk switched on. A disabled one only warns; Zygisk modules (LSPosed, Shamiko, ...) are not providers. Other modules are never disabled or removed. On YukiSU it says to switch the built-in YukiZygisk off, which otherwise disables KriZygisk.
- 🧹 Leftovers of a removed implementation (a replaced Zygisk Next/NeoZygisk never runs its own uninstall): data and boot scripts with "zygisk" in the name that no installed module owns (a module marked for removal owns nothing, so e.g. `/data/adb/rezygisk` of a ReZygisk being removed goes too) are removed at every install without a question (only under `/data/adb` and `/data/system_de`), together with the `leftovers.d` folders earlier versions moved them into. What cannot be removed stays listed.
- 🎨 The installer looks like the ASB installer: a framed header, sections (Root, Zygisk providers, Device, Install) with ✓/•/! rows, framed stops that say what to do, and a summary at the end; Russian when the system language is Russian.
- ⛔ Another Zygisk enabled later (installed after KriZygisk, or switched back on): that boot runs without KriZygisk, the other one runs alone, the card, Action and WebUI say which one, and it does not count as a failed boot. With one left, KriZygisk starts again at the next boot.
- 🔭 Weekly upstream watch: new YukiZygisk and YukiSU commits after the last reviewed ones go into one issue.
- 🧪 BTI probe (separate one-time module, not in the ZIP): tells whether an inline hook of a ZN module survives on BTI-guarded libc pages of an arm64 phone, stock and with the prepared fix. OnePlus 15 answered: stock hooks work (Dobby restores the patched page without PROT_BTI), no port needed.
- 🧲 Magisk: process flags no longer start `pm` (a Java VM) and up to three `magisk --sqlite` per app at boot; one snapshot of magisk.db and packages.list is read again only when they change, a DenyList or root-grant change drops the cached flags at once (magisk.db is watched), and a failed `magisk` keeps the last answers. The cached Clean and Root namespaces are slaves, so Clean's unmounts no longer reach Zygote's or init's mounts, and system_server waits until both are cached. The installed size does not grow.
- 🪝 ByteHook leaves KriZygisk's own library alone (its dlopen monitor no longer touches our GOT); the bhook build options are pinned.
- 🚪 KRILIKD exec gate: the client asks for protocol version 1 before arming; an older gate keeps working as before, an unknown answer falls back to tracing init.
- 🔏 Release ZIPs carry a GitHub build attestation (`gh attestation verify <zip> --repo krilikd-factory/KriZygisk`). The upstream watch also follows ReZygisk, NeoZygisk and Zygisk Next releases.
- 🗂 WebUI: the app list card is darker at the top and lighter below (it was the other way round).

---

- 🧭 Установка поверх другого Zygisk: установщик останавливается (ничего не изменено), если после перезагрузки рядом с KriZygisk заработал бы другой: включённый ReZygisk/BreZygisk, YukiZygisk, OnyxZygisk или любой модуль со своим Zygisk-демоном, инжектором или `libzygisk.so`, установленный и ждущий перезагрузки, или включённый Zygisk самого Magisk. Выключенный — только предупреждение; Zygisk-модули (LSPosed, Shamiko, ...) провайдерами не считаются. Чужие модули не выключаются и не удаляются. На YukiSU — подсказка выключить встроенный YukiZygisk, иначе YukiSU выключит KriZygisk.
- 🧹 Хвосты удалённого Zygisk (заменённый Zygisk Next/NeoZygisk не запускает свой uninstall): данные и boot-скрипты со словом «zygisk», которыми не владеет ни один установленный модуль (модуль, помеченный на удаление, ничем не владеет, так что, например, `/data/adb/rezygisk` удаляемого ReZygisk тоже чистится), удаляются при каждой установке без вопроса (только в `/data/adb` и `/data/system_de`), вместе с папками `leftovers.d`, куда их переносили прежние версии. То, что удалить не удалось, остаётся в списке.
- 🎨 Установщик оформлен как установщик ASB: заголовок в рамке, разделы (Root, Zygisk-провайдеры, Устройство, Установка) со строками ✓/•/!, остановки в рамке с тем, что делать, и итог в конце; по-русски, если язык системы русский.
- ⛔ Другой Zygisk включили позже (поставили после KriZygisk или снова включили): эта загрузка идёт без KriZygisk, другой работает один; карточка, Action и WebUI называют его, неудачной загрузкой это не считается. Когда останется один, KriZygisk запустится со следующей загрузки.
- 🔭 Еженедельное слежение за upstream: новые коммиты YukiZygisk и YukiSU после последних разобранных — в одном issue.
- 🧪 Проба BTI (отдельный разовый модуль, не в ZIP): проверяет, переживает ли inline-хук ZN-модуля страницы libc под защитой BTI на arm64-телефоне — как сейчас и с подготовленным исправлением. OnePlus 15 ответил: обычные хуки работают (Dobby возвращает странице права без PROT_BTI), переносить ничего не нужно.
- 🧲 Magisk: флаги процессов больше не запускают `pm` (Java VM) и до трёх `magisk --sqlite` на каждое приложение при загрузке; один снимок magisk.db и packages.list перечитывается только при их изменении, изменение DenyList или выдачи root сразу сбрасывает кэш флагов (magisk.db отслеживается), а при сбое `magisk` остаются прежние ответы. Сохранённые пространства Clean и Root стали slave, поэтому размонтирования в Clean больше не задевают подключения Zygote и init, а system_server ждёт, пока сохранятся оба. Размер установки не вырос.
- 🪝 ByteHook больше не трогает собственную библиотеку KriZygisk (его отслеживание dlopen не лезет в нашу GOT); параметры сборки bhook закреплены.
- 🚪 Exec gate KRILIKD: клиент перед взводом запрашивает протокол версии 1; со старым шлюзом всё работает как раньше, при незнакомом ответе — откат к трассировке init.
- 🔏 Релизные ZIP с аттестацией сборки GitHub (`gh attestation verify <zip> --repo krilikd-factory/KriZygisk`). Слежение за upstream охватывает и ReZygisk, NeoZygisk, релизы Zygisk Next.
- 🗂 WebUI: карточка списка приложений сверху темнее, снизу светлее (было наоборот).

---

## v3.1

- 🔑 Root apps (and the `su` shell they start) see module mounts again: the cached Root mount namespace is a snapshot of its own, not Zygote's, which drops module mounts at its first app fork (AdAway systemless hosts after replacing Zygisk Next). Host test e2e::root_namespace_is_a_snapshot.
- 🗂 WebUI: module rows show the ABIs of the module's Zygisk libraries and its description (two lines at most); the rows share the card's height; the top cards of Overview, Settings and Device are one size.
- 🪟 Liquid Glass cards use ASB's glass material and are as bright as ASB's.

---

- 🔑 Root-приложения (и запущенная ими оболочка `su`) снова видят подключения модулей: сохранённое пространство монтирования Root — собственный снимок, а не пространство Zygote, которое теряет подключения модулей при первом запуске приложения (systemless hosts AdAway после замены Zygisk Next).
- 🗂 WebUI: под именем модуля — ABI его Zygisk-библиотек и описание (не больше двух строк); строки делят высоту карточки; верхние карточки Обзора, Настроек и Устройства одного размера.
- 🪟 Карточки Liquid Glass используют материал стекла ASB и такие же яркие.

---

## v3.0

- ⚙️ First install starts with anonymous memory, the custom linker and init release after boot switched on, next to crash protection; updates keep saved settings.
- 🪶 Settings: the four switches without descriptions, compact rows (WebUI ≈2 KB smaller after minification).
- 🗂 New WebUI layout, no folds, four tabs, each on one screen without scrolling on a 6.7" phone: **Overview** is a centred status screen with the active modules under it (a very long list scrolls inside its card, never the page); **Settings** and **Device** open with the same kind of hero (Device shows the system name, SDK and ABI there) and keep their switches and buttons under it, near the tab bar and the thumb; **Settings** holds the hook engine and the switches; **Device** holds the environment and diagnostics; **Apps** keeps its list, the number of excluded apps is a badge on its tab. Sizes follow the screen height. The header logo's glow is no longer cut into a square. WebUI ≈5 KB smaller after minification.
- 🧹 Action shows the result, the checks and the modules only, without the technical log tail (the report still carries logcat and the kernel-log lines).
- 🛡 Crash protection: a library that two modules ship with the same Build ID no longer gets one of them suspended for a crash that could be either's; nobody is suspended then.
- 🍃 Daemon smaller: arm64 −2,792 bytes (no emulated TLS, atomics inline), armeabi-v7a −568, x86_64 −792, riscv64 −16 installed.
- ✅ CI checks the installed size per ABI against a pinned baseline and runs the host tests (daemon, hooks, ELF, scripts, Safe mode) and the WebUI tests on the minified release.
- 📱 HyperOS: the spawner hooks leave the app child, inline patches fail closed; the app child's maps are anonymized before the module callbacks.
- 🔗 ZN pltHook: a hook alone on its slot no longer allocates a stub slab.
- 🧾 WebUI: one-line module rows without author or description, short Device tiles, every card one shade (AMOLED and Liquid Glass), "Restart app" only on an app whose exclusion changed.

---

- ⚙️ Первая установка включает анонимную память, собственный линкер и освобождение init после загрузки вместе с защитой от падений; обновление сохраняет настройки.
- 🪶 Настройки: четыре переключателя без описаний, компактные строки.
- 🗂 Новый WebUI: без свёрток, четыре вкладки (Обзор, Настройки, Устройство, Приложения), каждая на одном экране.
- 🧹 Action показывает итог, проверки и модули без технического хвоста лога.
- 🛡 Защита от падений: общая библиотека с одинаковым Build ID у двух модулей больше никого не отключает.
- 🍃 Демон меньше: arm64 −2 792 байта, armeabi-v7a −568, x86_64 −792, riscv64 −16.
- ✅ CI сверяет установленный размер по каждому ABI с закреплённой базой и прогоняет хост-тесты и тесты WebUI.
- 📱 HyperOS: хуки spawner покидают дочерний процесс приложения, inline-патчи при сбое не применяются; карты памяти анонимизируются до обратных вызовов модулей.
- 🔗 ZN pltHook: одиночный хук в слоте не выделяет страницу заглушек.
- 🧾 WebUI: строка модуля в одну линию без автора и описания, короткие плитки Устройства, все карточки одного оттенка, «Перезапустите приложение» только у изменённых приложений.

---

## v2.9

- 🍃 About 590 KB installed on arm64 (v2.8: ≈780 KB), no feature removed; release ZIP under 1 MB.
- ⚙️ The daemon is plain C (230 → 82 KB): same requests, companions, ZN broker, crash guard and status files; 85 host cases incl. ASan + UBSan.
- 🪶 Loader without heavy libc++ containers; release binaries without the compiler banner; build ids and unwind tables kept.
- 🔄 KernelSU family: updates go live through hot install, WebUI "Apply" restarts userspace (~20 s) instead of rebooting.
- 🛡 The daemon backs off accept() on fd/memory exhaustion.
- 🌐 WebUI in Russian and English.

---

- 🍃 Около 590 КБ на устройстве (arm64; в v2.8 ≈780 КБ), ни одна функция не убрана; release-ZIP меньше 1 МБ.
- ⚙️ Демон на чистом C (230 → 82 КБ): те же запросы, компаньоны, брокер ZN, защита от падений и файлы статуса; 85 хост-тестов, в том числе ASan + UBSan.
- 🪶 Загрузчик без тяжёлых контейнеров libc++; в release-бинарниках нет строки компилятора; ID сборки и таблицы раскрутки сохранены.
- 🔄 Семейство KernelSU: обновление включается горячей установкой, «Применить» в WebUI перезапускает userspace (~20 с) вместо перезагрузки.
- 🛡 Демон не крутится на accept(), когда кончаются дескрипторы или память.
- 🌐 WebUI на русском и английском.

## v2.8

- 🧩 Modules read the right optional AppSpecializeArgs fields again (is_top_app was never true).
- 🫥 Release builds write nothing to logcat after an app starts (KriZygisk and its hook libraries); freed heap is wiped; neutral memfd names; HyperOS hyos_spawner scrubbed.
- 🍃 About 135 KB smaller installed on arm64, no feature removed.
- 🔓 Optional: release init after boot (Zygote restarts still caught).
- 🛠 packages.list watched; report explains an empty logcat.

---

- 🧩 Модули снова читают верные необязательные поля AppSpecializeArgs (is_top_app не был true).
- 🫥 Release ничего не пишет в logcat после запуска приложения (KriZygisk и библиотеки перехвата); память обнуляется; нейтральные имена memfd; hyos_spawner на HyperOS чистится.
- 🍃 Примерно на 135 КБ меньше на устройстве (arm64), без потери функций.
- 🔓 По желанию: отпускать init после загрузки (перезапуск Zygote ловится).
- 🛠 Отслеживается packages.list; отчёт объясняет пустой logcat.

## v2.7

- 🛟 Boot guard: after two boots in a row that do not finish, the next one starts without Zygisk (safe mode) instead of the root manager disabling the module. WebUI → "Try again" or a reinstall brings it back.
- 📱 Android 16 QPR2 / 17: correct Zygote arguments on AOSP-based ROMs (the OneUI layout only on Samsung); 16 KB page kernels supported.
- 🔒 No fd leaks in the daemon, no busy-wait in the config watcher, YukiPLT 192e931; unloadable ZN targets marked unsupported.
- 🍃 Lighter at rest: freed memory goes back to the system, one parked worker instead of two, 256 KiB stacks; smaller daemon and install.
- 🔐 Safe resetprop on supported OnePlus runs by itself once per boot (the same four keys), never in safe mode.
- 🎛 WebUI: Device, Diagnostics and Active modules open on tap; "Log to dmesg" lives in Diagnostics; colours match the cover; language menu in the header.
- 🧰 Action: one verdict first, then short checks, modules and the log tail.
- 🔑 Every root manager: KernelSU and all its forks, APatch/FolkPatch, Magisk/Kitsune Mask/Magisk Alpha.

⚠️ Remove other Zygisk providers and reboot before installing.

---

- 🛟 Защита от бутлупа: после двух незавершённых загрузок подряд следующая идёт без Zygisk (безопасный режим), а не отключение модуля root-менеджером. WebUI → «Попробовать снова» или переустановка возвращают Zygisk.
- 📱 Android 16 QPR2 / 17: верные аргументы Zygote на прошивках AOSP (раскладка OneUI — только на Samsung); поддержка ядер со страницами 16 КБ.
- 🔒 Демон без утечек дескрипторов, наблюдатель конфига без холостого цикла, YukiPLT 192e931; незагружаемые цели ZN помечены неподдерживаемыми.
- 🍃 Легче в простое: память возвращается системе, один ждущий поток вместо двух, стеки 256 КиБ; меньше демон и установка.
- 🔐 Безопасный resetprop на поддерживаемых OnePlus выполняется сам раз за загрузку (те же четыре ключа), в безопасном режиме — никогда.
- 🎛 WebUI: «Устройство», «Диагностика» и «Активные модули» открываются по нажатию; «Логи в dmesg» — в диагностике; цвета в тон обложке; меню языка в шапке.
- 🧰 «Действие»: сначала один итог, затем короткие проверки, модули и хвост лога.
- 🔑 Любой root-менеджер: KernelSU и все его форки, APatch/FolkPatch, Magisk/Kitsune Mask/Magisk Alpha.

⚠️ Перед установкой удалите другие Zygisk-провайдеры и перезагрузитесь.

Full notes / полные заметки: https://github.com/krilikd-factory/KriZygisk/releases
