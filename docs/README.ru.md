<p align="center">
  <a href="../README.md"><img src="https://img.shields.io/badge/🇬🇧%20English-1f2937?style=flat-square" alt="English"></a>
  <a href="README.ru.md"><img src="https://img.shields.io/badge/🇷🇺%20Русский-16a34a?style=flat-square" alt="Русский"></a>
</p>

<p align="center">
  <img src="https://raw.githubusercontent.com/krilikd-factory/KriZygisk/master/docs/assets/cover.svg" alt="KriZygisk — одна система с ядром KRILIKD и AutoSystemBoost" width="100%">
</p>

<p align="center">
  <sub><b>ОДНА СИСТЕМА · ПЕРЕХОД МЕЖДУ ПРОЕКТАМИ</b></sub><br>
  <a href="https://github.com/krilikd-factory/KRILIKD-kernel/blob/main/docs/README.ru.md"><img src="https://img.shields.io/badge/%E2%9A%A1_KRILIKD_Kernel-%D1%8F%D0%B4%D1%80%D0%BE-30363d?style=for-the-badge&labelColor=1d4ed8" alt="KRILIKD Kernel — ядро"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/blob/master/docs/README.ru.md"><img src="https://img.shields.io/badge/%F0%9F%A7%AC_KriZygisk-%F0%9F%93%8D_%D0%B2%D1%8B_%D0%B7%D0%B4%D0%B5%D1%81%D1%8C-059669?style=for-the-badge&labelColor=059669" alt="KriZygisk — вы здесь"></a>
  <a href="https://github.com/krilikd-factory/AutoSystemBoost/blob/main/docs/README.ru.md"><img src="https://img.shields.io/badge/%F0%9F%9A%80_AutoSystemBoost-%D0%BC%D0%BE%D0%B4%D1%83%D0%BB%D1%8C_%D0%BE%D0%BF%D1%82%D0%B8%D0%BC%D0%B8%D0%B7%D0%B0%D1%86%D0%B8%D0%B8-30363d?style=for-the-badge&labelColor=0f766e" alt="AutoSystemBoost — модуль оптимизации"></a>
</p>

<h1 align="center">KriZygisk</h1>

<p align="center"><strong>Один Zygisk для обоих API модулей — тихий в простое и честный в статусе.</strong></p>
<p align="center">🍃 <b>Около 590 КБ на устройстве</b> — и при этом оба API модулей, защита от падений для каждого модуля и WebUI внутри.</p>
<p align="center">Zygisk на основе ptrace для любого root-менеджера: KernelSU и его форки (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU…), APatch и FolkPatch, Magisk, Kitsune Mask и Magisk Alpha.</p>

<p align="center">
  <img src="https://img.shields.io/badge/ZYGISK_API-v5-16a34a?style=for-the-badge" alt="Zygisk API v5">
  <img src="https://img.shields.io/badge/ZYGISK_NEXT_API-v4-0f766e?style=for-the-badge" alt="Zygisk Next API v4">
  <img src="https://img.shields.io/badge/НА_УСТРОЙСТВЕ-≈590_КБ_(arm64)-16a34a?style=for-the-badge" alt="Около 590 КБ на устройстве, arm64">
  <img src="https://img.shields.io/badge/КОНФИГ-ПО_СОБЫТИЯМ-0ea5e9?style=for-the-badge" alt="Конфиг по событиям">
  <img src="https://img.shields.io/badge/WEBUI-RU_%2F_EN_%2F_AMOLED_%2F_GLASS-f59e0b?style=for-the-badge" alt="WebUI на русском и английском: AMOLED, светлая, Liquid Glass">
  <img src="https://img.shields.io/badge/PLT_HOOKS-HOST--TESTED-7c3aed?style=for-the-badge" alt="PLT-хуки с хост-тестами">
  <img src="https://img.shields.io/badge/ЛИЦЕНЗИЯ-GPL--3.0-dc2626?style=for-the-badge" alt="GPL-3.0">
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/krilikd-factory/KriZygisk/ci.yml?branch=master&style=for-the-badge&logo=github&label=CI" alt="CI"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/stargazers"><img src="https://img.shields.io/github/stars/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Звёзды" alt="Звёзды GitHub"></a>
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/releases/latest"><img src="https://img.shields.io/github/v/release/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Релиз&color=16a34a" alt="Последний релиз"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml?query=branch%3Amaster"><img src="https://img.shields.io/badge/⬇️_Скачать_(CI)-0f766e?style=for-the-badge&logo=github&logoColor=white" alt="Скачать"></a>
  <a href="../UPSTREAM.md"><img src="https://img.shields.io/badge/🧬_Происхождение_и_отличия-0f766e?style=for-the-badge&logo=github&logoColor=white" alt="Происхождение и отличия"></a>
  <a href="https://t.me/AutoSystemBoost/3425"><img src="https://img.shields.io/badge/Telegram-229ED9?style=for-the-badge&logo=telegram&logoColor=white" alt="Telegram"></a>
</p>

## ⚡ Что такое KriZygisk

KriZygisk внедряется в Zygote через `ptrace`. Он загружает модули **Magisk Zygisk API** (например, LSPosed) и модули **Zygisk Next API** (`zn_modules.txt`) одной реализацией. Он может заменить и встроенный Zygisk Magisk.

Чем он выделяется:

> 🛟 **Не уронит телефон.** Если модуль роняет Zygote или system_server, KriZygisk отключает только этот модуль до перезагрузки, остальные работают. Защита от бутлупов на уровне каждого модуля.
>
> 🚪 **Дружит с ядром KRILIKD.** На ядре со шлюзом exec Zygote ловится прямо при запуске, без трассировки init всю загрузку. С SUSFS размонтирование отдаётся ядру и не дублируется.
>
> 🍃 **Самый лёгкий полнофункциональный Zygisk из известных нам.** Около **590 КБ на устройстве** (arm64; v2.8 занимал ≈780 КБ, первые сборки ≈915 КБ), и ради этого ничего не вырезано: оба API модулей, защита от падений, статус каждого модуля, WebUI и диагностика на месте. Демон написан на чистом C, в загрузчике нет тяжёлых контейнеров C++, WebUI минифицирован. Более лёгкого Zygisk с тем же набором функций мы не знаем.
>
> 💤 **Тихий в простое.** Демон не просыпается: изменения ловятся через inotify, без опроса и таймеров. Лишние потоки уходят сами, демон не запускает вспомогательных утилит.
>
> 🔎 **Прозрачный.** WebUI показывает, загрузился ли каждый модуль. Кнопка «Действие» выдаёт один итог, короткую сводку и модули (без строк журнала), отчёт о сбое собирается в одно нажатие.
>
> 🧾 **Честный.** Битый конфиг не стирает список исключений, системные свойства без вашего согласия не меняются.
>
> 🤝 **Сделан для ASB.** AutoSystemBoost точно распознаёт KriZygisk и видит его реальное состояние.

## ✨ Возможности

| Область | Что вы получаете |
|:---|:---|
| 🧩 **Два API модулей** | Magisk Zygisk API v5 и Zygisk Next API v4 (inline-хуки через Dobby, PLT-хуки через YukiPLT, ByteHook или LSPlt, компаньоны), а также HyperOS Runtime API v1. |
| 🛟 **Защита от падений** | Модуль, уронивший Zygote или system_server, отключается до перезагрузки по ID сборки его библиотеки; остальные модули работают. Включена по умолчанию. |
| 🔎 **Статус каждого модуля** | В WebUI: «Загружен», «Не загрузился», «Нет точки входа», «Отклонён» или «Отключён до перезагрузки». Отчёт присылает один процесс, обычные запуски приложений лишних запросов не делают. |
| 🚪 **Шлюз exec KRILIKD** | На ядре KRILIKD с `CONFIG_KRILIKD_EXEC_GATE` Zygote ловится сразу после `execve()`, init не трассируется. Ядро само отпускает процесс через 3 с; на других ядрах всё как раньше. |
| 🧷 **KernelSU + SUSFS** | Размонтирование делает ядро; KriZygisk не дублирует размонтирование в Zygote и смену namespace. |
| 🚫 **Исключения и DenyList** | Выбранные пользовательские приложения не загружают модули, по желанию с размонтированием. Для DenyList менеджера: «Не трогать», «Без модулей» или «С модулями». |
| 🪶 **Мало места** | Около 590 КБ на устройстве для arm64 (armeabi-v7a ≈445 КБ, x86_64 ≈640 КБ, riscv64 ≈535 КБ), release-ZIP для всех четырёх ABI меньше 1 МБ. Каждый шаг измерен и записан в [SIZE_PLAN.md](SIZE_PLAN.md); ни одна функция не убрана. |
| 🔄 **Обновление без полной перезагрузки** | На KernelSU и его форках обновление включается через горячую установку менеджера; WebUI предлагает **«Применить»** — перезапуск userspace примерно за 20 с вместо перезагрузки ядра. В остальных случаях — обычная перезагрузка. |
| 🍃 **Лёгкий в простое** | Конфиг и отчёты о сбоях отслеживаются через inotify, без таймеров. Из 16 рабочих потоков в простое остаётся 1, остальные запускаются под нагрузку; у служебных потоков демона стек 256 КиБ, а освободившаяся память возвращается системе, когда демон и монитор простаивают. WebUI показывает, сколько памяти занимает сам KriZygisk. При старте демон не запускает утилит (`uname`, `chcon`, `chmod` заменены системными вызовами); на KernelSU остаётся одна проверка версии SUSFS. |
| 🧾 **Транзакционный конфиг** | Последний корректный список переживает битый или недописанный файл; защита поколений не пускает устаревшие ответы в кеш. |
| 🪝 **Надёжные хуки** | PLT-хуки ZN: своя цель у каждой библиотеки, учёт перезагрузки, оригинал рабочий сразу. Inline-хук пишется, пока остальные потоки удержаны вне изменяемых байт. |
| 🧰 **Диагностика** | Кнопка «Действие», отчёт в «Загрузки» по нажатию (без списка исключений), журнал прошлой незавершённой загрузки из pstore, по желанию логи в dmesg. |
| 🧪 **Безопасный resetprop для OnePlus** | Автоматически на поддерживаемом OnePlus, один раз за загрузку. Четыре разрешённых свойства, проверка устройства и окончания загрузки; на других устройствах ничего. |
| 🎨 **WebUI** | Тёмная AMOLED, светлая и **Liquid Glass**, русский и английский, никаких фоновых обновлений. |
| 🤝 **Связка с ASB** | Документированный интерфейс статуса (только чтение) для страницы устройства и `asbdiag`. |
| 🛡 **Безопасная установка** | Только один Zygisk: если включена другая реализация, установщик останавливается и ничего не меняет. |
| 📱 **Root-менеджеры** | KernelSU и его форки — KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU и другие (включая LKM late-load и эмулированный soft reboot) · APatch, FolkPatch · Magisk, Kitsune Mask, Magisk Alpha · `arm64-v8a`, `armeabi-v7a`, `x86_64`, `riscv64` · Android 7.1+ · HyperOS `hyos_spawner`. |

## 🆕 Что внутри

| Область | KriZygisk |
|:---|:---|
| 📂 Изменения исключений | **inotify**, блокирующий `poll()`, без таймера |
| 🧾 Битый `config.prop` | **последний корректный сохраняется**, кеш защищён поколениями |
| 🏷 Системные свойства | четыре разрешённых свойства отладки/ADB только на поддерживаемом OnePlus; больше ничего, на других устройствах ничего |
| 🪝 PLT-хуки ZN | **ключ — загруженный образ**; учёт перезагрузки; оригинал рабочий сразу; LSPlt `a89012e` |
| 🧹 После последнего unhook | **страницы восстановлены**, проверено самотестом жизненного цикла |
| 🛡 Установка | **останавливается**, если включён другой Zygisk, ничего не меняя |
| 🤝 AutoSystemBoost | **распознаётся точно**, документированный интерфейс статуса |
| 🪶 Логи при запуске | **только в debug**; предупреждения и ошибки сохранены |
| 🧷 KernelSU + SUSFS | **размонтирует ядро**; KriZygisk не дублирует размонтирование в Zygote и смену namespace |
| 🛟 Модуль уронил Zygote | **отключается только он**, до перезагрузки |
| 🚪 Как ловится Zygote | **шлюз exec KRILIKD**, иначе трассировка init |
| 🧵 Потоки демона в простое | **1** из 16, без таймеров |
| 💧 Освободившаяся память | **возвращается системе** в простое; расход виден в WebUI |
| 🧰 Сбой | **«Действие»**, отчёт по нажатию, журнал прошлой загрузки |

Исходники и тесты для каждого пункта — в [UPSTREAM.md](../UPSTREAM.md).

## 🆚 Сравнение

| | Zygisk Next | **KriZygisk** | NeoZygisk | ReZygisk | ZNNext |
| :--- | :---: | :---: | :---: | :---: | :---: |
| Лицензия | закрытый | **GPL-3.0** | GPL-3.0 | AGPL-3.0 | GPL-3.0 |
| Magisk Zygisk API | ✅ | ✅ v5 | ✅ v5 | ✅ v5 | ❌ |
| Zygisk Next API | ✅ | ✅ v4 | ❌ | ❌ | ✅ v4 |
| HyperOS Runtime API | ✅ | ✅ v1 | ❌ | ❌ | ✅ |
| Оба API в одном модуле | ✅ | ✅ | ❌ | ❌ | ❌ |

## 🚀 Установка

| Шаг | |
|:---:|:---|
| 0️⃣ | Удалите другие Zygisk-провайдеры (ReZygisk, BreZygisk, YukiZygisk, OnyxZygisk) в root-менеджере и перезагрузитесь. Zygisk Next, NeoZygisk и NyaZygisk заменяются на месте. |
| 1️⃣ | Скачайте ZIP со страницы [релизов](https://github.com/krilikd-factory/KriZygisk/releases/latest) (или свежую сборку из [артефактов CI](https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml?query=branch%3Amaster): `release` — для повседневного использования, `debug` — только для сбора логов). У каждого ZIP есть файл `.sha256`. |
| 2️⃣ | Установите из своего root-менеджера: KernelSU или любой его форк (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU…), APatch/FolkPatch или Magisk/Kitsune Mask/Magisk Alpha (в Magisk встроенный Zygisk должен быть **выключен**). |
| 3️⃣ | Перезагрузитесь и проверьте карточку: `🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote ✅`. |

| Требование | Минимум |
|:---|:---|
| Android | 7.1 (API 25) |
| KernelSU и форки (Next, SukiSU, ReSukiSU, YukiSU…) | ядро 10940, ksud 11425; форки со своей шкалой версий поддерживаются |
| APatch, FolkPatch | 10762 |
| Magisk, Kitsune Mask, Magisk Alpha | 26402, встроенный Zygisk выключен |

> [!IMPORTANT]
> **Одновременно — только одна реализация Zygisk.** KriZygisk сохраняет общий id семейства `zygisksu`, поэтому заменяет установленный Zygisk Next, NeoZygisk или NyaZygisk. У ReZygisk, BreZygisk, YukiZygisk и OnyxZygisk свои id; пока один из них включён, установщик останавливается и ничего не меняет. **Перед установкой KriZygisk удалите его в root-менеджере и перезагрузитесь.**

## 🎛 WebUI

- **Обзор.** Состояние монитора, Zygote и демона; root, прошивка, ядро и ABI; активные модули с метками `Zygisk` / `ZN`, целями и компаньонами.
- **Модуль ASB.** В карточке устройства: версия и состояние AutoSystemBoost (включён, выключен, будет удалён или не установлен) и установлена ли его Zygisk-часть или отложена. Только чтение.
- **Тема.** Переключатель в шапке: тёмная (AMOLED), светлая или Liquid Glass. Выбор запоминается; пока он не сделан, страница следует системной теме.
- **Настройки.** Анонимная память, собственный компоновщик, движок PLT-хуков и язык. Хранятся в `/data/system_de/nyazygisk/config.prop` и действуют для приложений, запущенных после изменения.
- **Исключение приложений.** Поиск и фильтр. Приложения с общим UID сгруппированы, требующие перезапуска — отмечены.
- **Наблюдение за config.prop.** Режим (`inotify` / деградация), состояние наблюдения, перечитывания и последняя ошибка.
- **Безопасный resetprop для OnePlus.** Карточки больше нет: на поддерживаемом OnePlus он срабатывает сам один раз за загрузку, итог последнего прохода виден в «Действии».

Статус читается при открытии страницы и по кнопке «Обновить»; в фоне ничего не обновляется. Рабочий каталог сохранил унаследованное имя: это пространство хранения и протокола, общее для демона, инжектора, монитора и WebUI.

### ⚗️ Экспериментальные опции

Обе **по умолчанию выключены**.

- **Анонимная память** (`anonymous_memory=1`) превращает отображения модулей в `/proc/self/maps` в анонимные. Если не запускается системный интерфейс или карточка показывает `🛰️ Monitor ❌`, выключите её первой.
- **Собственный компоновщик** (`custom_linker=1`) грузит модули встроенным ELF-загрузчиком, поэтому они не попадают в solist системного компоновщика. При необходимости он откатывается на системный.

## 🧷 Скрытие на уровне ядра (KernelSU + SUSFS)

На ядре KernelSU с SUSFS (например, KRILIKD) ядро само размонтирует следы модулей в каждом приложении из списка «Размонтировать модули» менеджера — в момент, когда приложение получает свой UID. Тогда KriZygisk эту работу не повторяет:

- демон оставляет `kernel_umount` в KernelSU **включённым**, а не выключает его;
- пространство монтирования Zygote не сканируется и не размонтируется;
- приложения, которые размонтирует ядро, не переключаются в чистое пространство монтирования KriZygisk.

То, чего ядро не покрывает, работает как раньше: приложения из собственного списка исключений KriZygisk с размонтированием, `webview_zygote`, модули с `FORCE_DENYLIST_UNMOUNT`, очистка следов в компоновщике (solist) и в памяти Zygote.

Демон решает один раз за загрузку и пишет `kernel_hiding.status` рядом с `config.prop`; в WebUI это плитка **Скрытие: Ядро · SUSFS v…** или **KriZygisk**. Ключ в `config.prop`:

| `kernel_hiding=` | Поведение |
|:---|:---|
| `auto` (по умолчанию) | отдать ядру на KernelSU, если `ksu_susfs` / `susfs` в `/data/adb/ksu/bin` сообщает версию |
| `on` | отдать ядру на любом KernelSU |
| `off` | KriZygisk размонтирует сам и выключает `kernel_umount`, как раньше |

На APatch и Magisk KriZygisk всегда размонтирует сам. Настройка применяется после перезагрузки.

## 🛟 Защита от падений и диагностика

- **Защита от падений** (включена по умолчанию, `crash_protection=0` выключает). Если Zygote или system_server упал внутри модуля, демон читает tombstone, находит модуль по ELF build id его библиотеки и отключает **только этот модуль** до следующей перезагрузки. Остальные модули продолжают работать, WebUI показывает баннер. Строго намеренно: только Zygote и system_server и только кадр падения (или первый кадр после libc при abort).
- **Итог загрузки модулей.** В WebUI у каждого модуля метка: *Загружен*, *Не загрузился*, *Нет точки входа*, *Отклонён* или *Отключён до перезагрузки*. Итог присылает первый процесс, загрузивший модули после запуска или обновления, поэтому обычные запуски приложений лишних запросов не делают.
- **Приложения из DenyList** (`denylist_mode`): *Не трогать*, *Без модулей* (размонтировать и ничего не грузить) или *С модулями* (размонтировать и грузить; по умолчанию, как раньше).
- **Кнопка «Действие» и отчёт.** «Действие» выдаёт строку итога, сводку с отметкой в каждой строке (`+` в порядке, `!` предупреждение, `x` ошибка, `?` неизвестно, `-` неприменимо), и модули `system_server`, без строк журнала (журнал попадает в отчёт); итог повторяется последней строкой, потому что KernelSU Next прокручивает экран в конец. При поломке код выхода 1. «Сохранить отчёт в «Загрузки»» (вкладка «Устройство» в WebUI) сохраняет архив в «Загрузки» только по нажатию: статус, журнал KriZygisk и сбои Zygote и system_server прошлой загрузки, без списка исключений. Если загрузка не завершилась, следующая сохраняет её журнал консоли из pstore (локально, только root).
- **Логи в dmesg** (`dmesg_log=1`, по умолчанию выключено) дублируют ключевые события демона в журнал ядра, чтобы они пережили сбой.

## 🚪 Шлюз exec в ядре KRILIKD

На ядре KRILIKD, собранном с опциональным **шлюзом exec** (`CONFIG_KRILIKD_EXEC_GATE`), монитор больше не трассирует init всю загрузку. Ядро на мгновение придерживает Zygote сразу после `execve()` и сообщает монитору, а тот подключается прямо к Zygote; дальше передача инжектору та же, что раньше. init не останавливается на каждом fork, и init больше никто не трассирует.

- Включается сам, если есть `/dev/krilikd_exec_gate`; `exec_gate=off` в config.prop оставляет прежнюю трассировку init.
- Защита в ядре: удержанный процесс через 3 с продолжает сам, закрытие устройства (выход или падение монитора) отпускает всё, а больше 5 удержаний за минуту выключают шлюз до перезагрузки. Тогда монитор возвращается к трассировке init.
- «Действие» показывает `exec_gate` или `ptrace_init` в строке «Перехват Zygote». На любых других ядрах всё работает как раньше.

## 🪝 PLT-хуки для ZN-модулей

ZN-модули хукают импорты через `pltHook`. Движком по умолчанию остаётся YukiPLT, ByteHook и LSPlt выбираются в WebUI, а менеджер цепочек вокруг них стал строже:

| Случай | Было | KriZygisk |
|:---|:---|:---|
| Две библиотеки в одном APK | второй хук цеплялся к цепочке первой, её собственный GOT не патчился | у каждой загрузки своя цепочка |
| Библиотеку выгрузили и загрузили снова | новый хук цеплялся к устаревшей цепочке и не вызывался | устаревшая цепочка отбрасывается без записи, хук ставится |
| Поток уже внутри обработчика | мог прыгнуть в пустой оригинал | трамплин заполняется до публикации `*original` |
| Образ, который LSPlt не может сопоставить | запрос оставался в очереди с мёртвым указателем | сопоставляется в том же вызове или отклоняется |
| Импорт в упакованной `DT_ANDROID_RELA` | LSPlt не находил | находится (LSPlt `a89012e`) |
| Анонимный образ / образ custom linker | непонятная ошибка | явное «не поддерживается» |

`loader/test/zn_hook_host` собирает настоящий `zn_hook.cpp` с настоящими LSPlt и YukiPLT и прогоняет 38 случаев — в обычной сборке и под ASan/UBSan. Это хост-тесты, не проверка на телефоне. Окно между двумя `mremap` при первом патче LSPlt — известное ограничение апстрима; у YukiPLT (по умолчанию) такого окна нет.

## 🧪 Безопасный resetprop для OnePlus

KriZygisk **не применяет** `spoof.prop` — файл, который при загрузке переписывал свойства загрузчика, verified boot, vbmeta, гарантии, OEM unlock и сборки. Старый `spoof.prop` остаётся на диске, но не читается.

Единственный, кто пишет свойства, — этот фиксированный профиль. Он срабатывает сам, один раз за загрузку и только на поддерживаемом OnePlus (переключателя больше нет):

| Ключ | Значение | Пишется, только если |
|:---|:---:|:---|
| `ro.debuggable` | `0` | свойство есть и отличается |
| `ro.secure` | `1` | свойство есть и отличается |
| `ro.adb.secure` | `1` | свойство есть и отличается |
| `ro.force.debuggable` | `0` | свойство есть и отличается |

- ✅ Срабатывает один раз за загрузку на стадии boot-completed (Magisk: после `resetprop -w sys.boot_completed`), никогда до окончания загрузки, никогда в Safe mode KriZygisk и никогда повторно в ту же загрузку: если позже значение изменит другой компонент, борьбы не будет, следующая загрузка проверит снова. Без циклов ожидания и фоновых процессов.
- ✅ Нужны минимум два системных свойства (только чтение), которые согласно говорят «OnePlus»; иначе ничего не записывается. Пока модель не подтверждена, она помечена как *непроверенная*.
- ✅ Никогда не создаёт свойство, не переписывает правильное, пишет только когда `resetprop` и `getprop` видят одно и то же текущее значение, и засчитывает запись, только если оба читают обратно целевое.
- ❌ Никогда не трогает `ro.boot.*`, vbmeta, verified boot, гарантию, OEM unlock, идентичность сборки и `persist.*`.
- ❌ Это **не** способ скрыть root, Zygisk или разблокированный загрузчик и **не** обход аттестации, проверок банков или античитов.

## 🤝 ASB + KriZygisk

KriZygisk — Zygisk-провайдер, которого [AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost) распознаёт по имени:

- **Точное распознавание.** Реестр провайдеров ASB знает `zygisksu` + `KriZygisk`, поэтому Zygisk-библиотеки ASB включаются для него без догадок.
- **Реальное состояние.** Страница диагностики ASB и `asbdiag` читают документированные файлы статуса KriZygisk и показывают «работает / частично / не работает», наблюдение за конфигом и безопасный resetprop. Файл с прошлой загрузки помечается как устаревший, а не текущий.
- **Легче на каждом запуске приложения.** Логи установки хуков и плана ZN-модулей в release-сборке только отладочные; предупреждения и ошибки сохранены.

Интерфейс статуса (только чтение, только фиксированные коды) в рабочем каталоге `/data/system_de/nyazygisk/`:

| Файл | Поля |
|:---|:---|
| `module.prop` | `name=KriZygisk`, `monitor_status`, `zygote_<abi>_status`, `daemon_<abi>_status` |
| `watcher.status` | `watcher_mode`, `watcher_watch_state`, `app_list_watch`, `last_result`, `last_error`, счётчики |
| `safe-resetprop.status` | `state`, `applied`, `already_ok`, `skipped_absent`, `errors` |

Рекомендуемая связка на OnePlus: **KernelSU Next** + KriZygisk + ASB. APatch, Magisk и другие сборки KernelSU по-прежнему поддерживаются.

## 🕶 Как работает DenyList

Systemless root монтирует оверлеи вместо изменения разделов. DenyList скрывает их, управляя пространством монтирования каждого приложения.

| Состояние приложения | Видит | Для чего |
|:---|:---|:---|
| **Выдан root** | монтирования root и модулей | приложения, которым нужен root |
| **В DenyList** | чистое пространство | приложения, проверяющие root |

KriZygisk снимает следы root **с самого Zygote** — после проверки безопасности, которая отменяет снятие, если модуль даёт критичные ресурсы, например оверлей в `/product`. Иначе он **переключает** порождённое приложение в заранее сохранённое чистое пространство через `setns`.

- **APatch / KernelSU:** включите **Umount modules** для приложения.
- **Magisk:** используйте **Configure DenyList**.

> [!IMPORTANT]
> Держите **Enforce DenyList** в Magisk выключенным. Это собственный механизм Magisk, отдельный от KriZygisk; он может с ним конфликтовать.

**Известное ограничение:** в Zygisk Next и ZNNext ZN-модули могут целиться в любой процесс, запущенный init. KriZygisk перехватывает только Zygote и `hyos_spawner`.

## 🛠 Сборка

Нужны JDK 21, Android SDK 37 с NDK `27.2.12479018` и CMake 4.1.2.

```sh
./gradlew zipRelease zipDebug                  # -> module/build/outputs/release/KriZygisk-*.zip (+ .sha256)
loader/test/zygiskd_host/run.sh               # контракт демона + сквозной протокол (хост, обычная сборка + ASan/UBSan)
sh module/test/safe-resetprop/run.sh           # безопасный resetprop с подменным resetprop
node module/test/webui/run.js                  # WebUI в Chromium (Playwright)
loader/test/zn_hook_host/run.sh                # ZN pltHook с настоящими LSPlt + YukiPLT (хост, обычная сборка + ASan/UBSan)
```

## 🙏 Благодарности

- [NeoZygisk](https://github.com/JingMatrix/NeoZygisk) от JingMatrix и [NyaZygisk](https://github.com/HSSkyBoy/NyaZygisk) от NkBe — код, на котором построен KriZygisk (ядро Zygisk, Zygisk Next API, очистка следов).
- [Magisk](https://github.com/topjohnwu/Magisk) и [Zygisk Next](https://github.com/Dr-TSNG/ZygiskNext) — Zygisk и ZN API.
- [ZNNext](https://github.com/VeryBaaad/ZNNext), [Dobby](https://github.com/LSPosed/Dobby), [rv64hook](https://github.com/eirv/riscv64-inline-hook), [YukiPLT](https://github.com/Rouyashiki/YukiPLT), [LSPlt](https://github.com/LSPosed/LSPlt), [xz-embedded](https://github.com/tukaani-project/xz-embedded).

KriZygisk — не релиз upstream и не одобрен авторами upstream. Основа, ссылки на upstream и все намеренные отличия — в [UPSTREAM.md](../UPSTREAM.md).

## ⚖️ Лицензия

[GNU General Public License v3.0](../LICENSE), как у NeoZygisk и NyaZygisk.
