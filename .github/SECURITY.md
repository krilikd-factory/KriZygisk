# 🔒 Security policy · Безопасность

[🇬🇧 English](#-english) · [🇷🇺 Русский](#-русский)

## 🇬🇧 English

KriZygisk runs as root on the phone and injects code into Zygote, so it touches every app. A flaw
that lets an app, a file, a module or a setting reach root or another app's process through
KriZygisk (its daemon socket, its work directory, its WebUI), or that leaks private data from the
phone, is a vulnerability.

**How to report.** Privately, on this repository's **Security** tab → **Report a vulnerability**
([direct link](https://github.com/krilikd-factory/KriZygisk/security/advisories/new)). Only the
maintainer sees the report. Describe what can be done, on which KriZygisk version, root manager
and phone, and the steps to reproduce it.

- Do not open a public issue and do not post details in the Telegram group.
- Do not attach logs or reports to the advisory unless they are needed; if they are, send them to
  [@KRILIKD_AI](https://t.me/KRILIKD_AI) privately and give the log number in the report
  ([what a log contains](https://github.com/krilikd-factory/AutoSystemBoost/blob/main/docs/LOG_PRIVACY.md)).
- If the **Report a vulnerability** button is missing, open a public issue titled
  "Security contact request" **without any details**; the maintainer will answer with a private
  way to talk.

**Supported versions.** The latest release and the current test build of the
[Zygisk topic](https://t.me/KRILIKD/3425). Fixes go into the next test build and the next release;
older releases are not patched.

**What happens next.** You get an answer as soon as the report is read. A confirmed problem is
fixed first, then described in the release notes, with credit if you want it.

The other KRILIKD projects have their own Security tabs:
[KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/security) ·
[KriSUSFS](https://github.com/krilikd-factory/KriSUSFS/security) ·
[KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY/security) ·
[AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost/security).

## 🇷🇺 Русский

KriZygisk работает на телефоне с правами root и внедряет код в Zygote, то есть касается каждого
приложения. Уязвимость — это ошибка, через которую приложение, файл, модуль или настройка
получает root или доступ к чужому процессу через KriZygisk (его сокет демона, рабочую папку,
WebUI), или через которую утекают личные данные с телефона.

**Как сообщить.** Приватно: вкладка **Security** этого репозитория → **Report a vulnerability**
([прямая ссылка](https://github.com/krilikd-factory/KriZygisk/security/advisories/new)). Отчёт
видит только разработчик. Опишите, что можно сделать, на какой версии KriZygisk, root-менеджере и
телефоне, и шаги для повторения.

- Не открывайте публичную задачу и не пишите подробности в группе Telegram.
- Логи и отчёты прикладывайте, только если без них никак; тогда отправьте их боту
  [@KRILIKD_AI](https://t.me/KRILIKD_AI) в личку и укажите в отчёте номер лога
  ([что содержит лог](https://github.com/krilikd-factory/AutoSystemBoost/blob/main/docs/LOG_PRIVACY.md#-русский)).
- Если кнопки **Report a vulnerability** нет, откройте публичную задачу с заголовком
  «Security contact request» **без подробностей** — разработчик ответит и предложит приватный канал.

**Поддерживаемые версии.** Последний релиз и текущая тестовая сборка из
[темы Zygisk](https://t.me/KRILIKD/3425). Исправление выходит в следующей тестовой сборке и
следующем релизе; старые релизы не правятся.

**Что дальше.** Ответ придёт, как только отчёт прочитан. Подтверждённая проблема сначала
исправляется, потом описывается в заметках к выпуску — с упоминанием автора, если он этого хочет.

У остальных проектов KRILIKD свои вкладки Security:
[KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/security) ·
[KriSUSFS](https://github.com/krilikd-factory/KriSUSFS/security) ·
[KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY/security) ·
[AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost/security).
