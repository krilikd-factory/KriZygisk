<!-- English or Russian. Do not paste logs, serial numbers, IMEI, account data or network identifiers. -->

**What changes for the user · Что меняется для пользователя**


**How it was checked · Как проверено**
- [ ] Host tests (`host-tests` in ci.yml; `zygiskd_host` and `ptracer_host` with sudo) · тесты на хосте (`zygiskd_host` и `ptracer_host` через sudo)
- [ ] `python3 module/test/size_budget/check.py <release ZIP>` — no growth · без роста
- [ ] On a phone · на телефоне: <!-- model, firmware, root manager · модель, прошивка, root-менеджер --> / not run on a phone · на телефоне не запускалось

**Also updated · Также обновлено** <!-- delete what does not apply · удалите лишнее -->
- [ ] README / README.ru
- [ ] WebUI texts in every locale · тексты WebUI во всех языках
- [ ] Status contract and `diagnostics.sh` · контракт статуса и `diagnostics.sh`
- [ ] UPSTREAM.md (a new difference from NeoZygisk · новое отличие от NeoZygisk)

Related issue or log number · Связанная задача или номер лога:
