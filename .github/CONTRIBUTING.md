# 🛠️ Contributing · Как прислать правку

[🇬🇧 English](#-english) · [🇷🇺 Русский](#-русский)

## 🇬🇧 English

**Before you start.** For anything larger than a typo, open an
[issue](https://github.com/krilikd-factory/KriZygisk/issues/new/choose) or write in the
[Offers topic](https://t.me/KRILIKD/51) first, so the change fits the project's plan. Bugs follow
[SUPPORT.md](SUPPORT.md): the log goes to the bot privately, the issue cites its number.

**A pull request.**

- One topic per pull request; target `main`.
- Describe what changes for the user and how you checked it on a phone (model, firmware, root
  manager), or say that it was not run on a phone.
- KriZygisk changes only what it can prove: check that a file, symbol or kernel interface exists
  before using it, fall back to the documented path when it does not, and report *unknown*
  instead of guessing. Every difference from upstream NeoZygisk is listed in
  [UPSTREAM.md](../UPSTREAM.md).
- The installed size must not grow: `python3 module/test/size_budget/check.py <release ZIP>` fails the build on
  any growth per ABI ([size plan](../docs/SIZE_PLAN.md)).
- When you change a feature, update its counterparts: the English and Russian READMEs, the WebUI
  texts in both locales (RU, EN), the status contract (`*.status`, `status.json`) and `diagnostics.sh`.
- Never add serial numbers, IMEI, account data, network identifiers or logs to the repository.
- The *One author* check marks a commit that carries a tool's name as author, committer or
  co-author: the maintainer applies accepted changes under the project's own name.

**Tests.** Build, then run the host tests from the repository root. The daemon and monitor tests
act as root (they check root peers, drop to app uids and trace a fake init in a namespace), so
they run with `sudo`; the others run as an ordinary user:

```sh
./gradlew zipRelease zipDebug
sudo env "PATH=$PATH" bash loader/test/zygiskd_host/run.sh
sudo env "PATH=$PATH" bash loader/test/ptracer_host/run.sh
bash module/test/diagnostics/run.sh
node module/test/webui/run.js
```

The full list is the `host-tests` job of [ci.yml](workflows/ci.yml); CI also runs the WebUI tests,
the fuzz targets and the emulator end-to-end test. A pull request that fails them is not merged.

**Language.** Code, comments and commit messages in English; user texts in English and Russian
(the WebUI and the installer have no other languages).

**License.** Contributions are accepted under the project's license, GPL-3.0
([LICENSE](../LICENSE)).

## 🇷🇺 Русский

**Прежде чем начать.** Для всего, что больше опечатки, сначала откройте
[задачу](https://github.com/krilikd-factory/KriZygisk/issues/new/choose) или напишите в тему
[Offers/Предложения](https://t.me/KRILIKD/51), чтобы правка совпала с планом проекта. Ошибки — по
[SUPPORT.md](SUPPORT.md): лог боту в личку, в задаче — его номер.

**Pull request.**

- Одна тема на один pull request, в ветку `main`.
- Опишите, что меняется для пользователя и как вы проверили это на телефоне (модель, прошивка,
  root-менеджер), или честно напишите, что на телефоне не запускали.
- KriZygisk меняет только то, что может подтвердить: проверьте, что файл, символ или интерфейс
  ядра есть, прежде чем на него опираться, при его отсутствии идите по описанному запасному пути и
  пишите *unknown* вместо догадки. Каждое отличие от NeoZygisk записано в [UPSTREAM.md](../UPSTREAM.md).
- Размер установленного модуля не должен расти: `python3 module/test/size_budget/check.py <ZIP релиза>`
  валит сборку при любом росте на любой ABI ([план размера](../docs/SIZE_PLAN.md)).
- Меняя функцию, обновите её двойников: английский и русский README, тексты WebUI на обоих языках (RU, EN),
  контракт статуса (`*.status`, `status.json`) и `diagnostics.sh`.
- Не добавляйте в репозиторий серийные номера, IMEI, данные аккаунтов, сетевые идентификаторы и логи.
- Проверка *One author* отмечает коммит, где автором, коммиттером или соавтором указан инструмент:
  принятые правки владелец вносит от имени проекта.

**Тесты.** Соберите модуль и запустите тесты на хосте из корня репозитория. Тесты демона и
монитора играют роль root (проверяют root-собеседника, переходят на uid приложений, трассируют
поддельный init в пространстве имён), поэтому идут через `sudo`; остальные — обычным пользователем:

```sh
./gradlew zipRelease zipDebug
sudo env "PATH=$PATH" bash loader/test/zygiskd_host/run.sh
sudo env "PATH=$PATH" bash loader/test/ptracer_host/run.sh
bash module/test/diagnostics/run.sh
node module/test/webui/run.js
```

Полный список — задание `host-tests` в [ci.yml](workflows/ci.yml); CI также гоняет тесты WebUI,
фаззинг и сквозной тест на эмуляторе. Pull request, который их не проходит, не вливается.

**Язык.** Код, комментарии и сообщения коммитов — по-английски; тексты для пользователя — по-английски
и по-русски (других языков у WebUI и установщика нет).

**Лицензия.** Правки принимаются под лицензией проекта GPL-3.0 ([LICENSE](../LICENSE)).
