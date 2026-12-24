<!-- Промт для нового чата: продолжение работы над KriZygisk. Обновляй его, когда меняются версия,
     правила или окружение сборки. Актуально на v4.4 (2026-12-18). -->

Продолжаем улучшать KriZygisk — мой ptrace-Zygisk для KernelSU (и форков), APatch и Magisk. Работай в репозитории GitHub `krilikd-factory/KriZygisk`, отвечай мне по-русски.

## Где что лежит
- `krilikd-factory/KriZygisk`, ветка **`master`** — текущий релиз **v4.4**. Нумерация: то, что сначала вышло как v5.0 (всё из KriZygisk 4.2 плюс всё, что умел NyaZygisk v2.7), переименовано в **v4.3**; дальше вышел v4.4 (чистка размонтирования для исключённых приложений, ColorOS/OxygenOS). Ветка `main` по умолчанию отстаёт: релизы и CI идут с `master`, перед работой сверься с `git log origin/master`.
- `krilikd-factory/KriZygisk-2`: ветка `main` — исходный NyaZygisk v2.7 (коммит `45d7f73` «Add files via upload»), его используй как эталон upstream. Рабочая ветка с копией v5.0 — `claude/elegant-carson-13exjh`.
- Перед любой правкой прочитай `UPSTREAM.md`: раздел «Intentional differences» (пронумерованные правила), таблицы «Upstream review …», «NyaZygisk features ported in v4.3» и «Fingerprint divergence from NyaZygisk». Там же записано, что перенесено, что нет и почему. После переноса чего-либо добавляй туда строку.
- Устройство: C-демон `loader/src/daemon` (zygiskd), C++ монитор/трассировщик `loader/src/ptracer` (libzygisk_ptrace.so), инжектор `loader/src/injector` (libzygisk.so), мост в init `loader/src/init_bridge` (libsys_bridge.so), модуль и WebUI в `module/src`. Шлюз exec KRILIKD, detach_init_after_boot, ZN-модули (в том числе в нативных сервисах), бюджет размера.

## Обязательные правила
1. **Ничего не вырезать.** Каждая функция KriZygisk и NyaZygisk остаётся. Облегчать модуль можно, но без потери функциональности и эффективности.
2. **Авторство только моё.** Все коммиты от `krilikd <240499721+krilikd@users.noreply.github.com>`, и автор, и коммиттер, например через `git -c user.name=krilikd -c user.email=240499721+krilikd@users.noreply.github.com commit …`. Никаких строк Co-Authored-By и Claude-Session, никаких упоминаний Claude/Anthropic и идентификаторов моделей в коммитах, коде и документации. Проверь `git log -1 --format='%an <%ae> | %cn <%ce>'` перед пушем (у `git am` коммиттер по умолчанию чужой). Мою почту никуда не подставлять.
3. **Правило №26 (изменено в v4.3): скрытие от детекторов входит в задачи проекта.** Доработки upstream, которые не дают приложениям увидеть внедрение (анонимизация и чистка maps, отсутствие следов в ctime procfs, mount ID без пропусков и т. п.), переносятся как обычные исправления. Не берётся только то, что стоит функций, стабильности или безопасности самого устройства: никаких SELinux-правил вида `allow *`, никакого переписывания свойств по умолчанию. Новое поведение привязывай к существующим переключателям (`anonymous_memory`, размонтирование для DenyList и исключённых приложений), где это уместно.
4. **Отпечаток не повторяет upstream.** Имена memfd, сокетов и разделяемой памяти свои, не из NyaZygisk (см. «Fingerprint divergence» в `UPSTREAM.md`): при переносе кода не возвращай upstream-строки, бери константы из `loader/src/include/zkd_misc.h`. Рабочий каталог `/data/system_de/kzd` и совместимые имена файлов остаются как есть — это протокол, а не брендирование; id модуля свой, `krizygisk` (правило №1 и «Own module id»).
5. **Новое — по желанию.** Рискованные новые пути выключены по умолчанию и выключаются без переустановки (ключ в `config.prop` и переключатель в WebUI). С настройками по умолчанию модуль ведёт себя предсказуемо.
6. **WebUI только на русском и английском.** Новые строки — только RU и EN. Вёрстка страниц должна помещаться в один экран при 393–412 px (это проверяют тесты WebUI). `setInterval` запрещён, используй цепочку `setTimeout`.
7. **Бюджет размера.** `module/test/size_budget/check.py <release.zip>` должен проходить. Рост допускается только ради функций: тогда `KZ_SIZE_ALLOW_GROWTH=1 … --update` и указать рост в заметках к релизу.
8. **Git:** не создавать PR, пока я не попрошу. Force-push только с моего отдельного разрешения. Пушить в `master` KriZygisk можно, только fast-forward. `update.json` вручную не трогать: его переписывает workflow Release.
9. Изменения отражать в документации: `UPSTREAM.md`, `docs/release-notes/vX.Y.md` (EN и RU, один файл на релиз), `docs/CHANGELOG.md` (EN и RU), затем `python3 .github/scripts/changelog.py` (он генерирует корневой `CHANGELOG.md`), `docs/TELEGRAM_RELEASE.txt`. Новая версия — `verName` в `build.gradle.kts`.

## Сборка и проверки (облачный контейнер)
- Android SDK: cmdline-tools, `platforms;android-37.0`, `build-tools;37.0.0`, `cmake;4.1.2`, NDK r27c (`ndk/27.2.12479018`). `ANDROID_HOME=ANDROID_SDK_ROOT=/opt/android-sdk`.
- Maven Central через прокси отвечает 429, поэтому gradle запускать с init-скриптом зеркала (`mirror.gradle`):
  ```groovy
  def mirror = 'https://maven-central.storage-download.googleapis.com/maven2/'
  def fix = { handler ->
    handler.removeAll { it instanceof MavenArtifactRepository && it.url.toString().contains('repo.maven.apache.org') }
    def r = handler.maven { url mirror; name 'CentralMirror' }
    handler.remove(r); handler.addFirst(r)
  }
  beforeSettings { settings -> settings.pluginManagement { repositories { fix(delegate) } } }
  settingsEvaluated { settings ->
    fix(settings.pluginManagement.repositories)
    fix(settings.dependencyResolutionManagement.repositories)
  }
  ```
  `./gradlew zipRelease --init-script mirror.gradle --max-workers=3 -Dorg.gradle.jvmargs=-Xmx3072m --console=plain` → `module/build/outputs/release/*.zip`.
- Host-тесты: `loader/test/*/run.sh`. Запускать с `CC=clang CXX=clang++`: gcc падает на `-Wformat-truncation` в нетронутом файле. Для ASan нужен `libclang-rt-18-dev`. `common_host` и `elf_sym_host` хотят историю: `git fetch origin history-2026-12-15`. Для `ptracer_host` нужен busybox.
- Тесты модуля: `module/test/{diagnostics,entry_safe,providers,safe-resetprop}/run.sh` (в sh, dash, mksh, bash; нужны `busybox`, `mksh`), WebUI — `node module/test/webui/run.js` (+ `html_min.js`).
- `loader/src/linker/test/spoof_rwx_test.cpp` и `config_toggle_test.cpp` можно запустить без Android-rootfs: собрать статически через NDK `x86_64-linux-android30-clang++ -static` вместе с `common/misc.c` и заглушкой `__android_log_*`.
- CI: `.github/workflows/ci.yml` (сборка → 16 KB pages → бюджет размера → «Publish artifacts to Telegram» мне в личку, затем host-тесты, WebUI, эмуляторы API 28–37). Пуш в `master` CI не запускает, нужен запуск вручную: `gh api -X POST repos/krilikd-factory/KriZygisk/actions/workflows/ci.yml/dispatches -f ref=master`. Дождись зелёного и шага Telegram.

## Что можно делать дальше (предложи порядок, потом делай)
- Свежий обзор upstream: NyaZygisk, ReZygisk, YukiZygisk, NeoZygisk, Zygisk Next — коммиты после последней строки «Upstream review …» в `UPSTREAM.md`. Переносить всё полезное, теперь включая маскировку (правило №26), с записью в `UPSTREAM.md`.
- Пункты K1–K6 из таблицы YukiZygisk в `UPSTREAM.md` (K3 — самопроверка пропусков mount ID для приложения из DenyList, K4 — режим «только Zygisk», K5 — «внедрение не завершилось» как отдельное состояние, K6 — внедрение без ptrace после проверки шлюза exec на телефоне).
- Ещё не проверено на телефоне: ZN в нативных сервисах (`zn_services=1`), мост в init (`init_agent=1`), `spoof_props=1`, чистка maps и mountinfo, новое размонтирование v4.4. Подготовь план проверки и диагностику (что смотреть в логах и WebUI), чтобы я проверил на OnePlus 15.
- Облегчение без потерь: места роста размера с v4.2 (ptracer +21–35 КБ, libsys_bridge 15–21 КБ) — см. `docs/SIZE_PLAN.md`.
- По желанию (сначала спроси меня): сделать умолчания как в NyaZygisk (init_agent включён, ZN в сервисах всегда); переписать авторство старого коммита `4753fe3` в ветке KriZygisk-2 (нужен force-push).
- Если `master` ушёл вперёд чужой сессией (так уже было: v5.0 → v4.3 → v4.4), сначала `git fetch origin master`, влей его в рабочую ветку и только потом правь.

Когда закончишь шаг: прогони тесты и сборку, закоммить от krilikd, fast-forward в `master` и в ветку KriZygisk-2, запусти CI, чтобы сборка пришла в Telegram, и кратко отчитайся, что изменилось и что проверено.
