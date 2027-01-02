<p align="center">
  <a href="README.md"><img src="https://img.shields.io/badge/🇬🇧%20English-16a34a?style=flat-square" alt="English"></a>
  <a href="docs/README.ru.md"><img src="https://img.shields.io/badge/🇷🇺%20Русский-1f2937?style=flat-square" alt="Русский"></a>
</p>

<p align="center">
  <img src="docs/assets/readme-cover.svg" alt="KriZygisk — one system of five: KRILIKD Kernel, KriSUSFS, KriZygisk, KRINTEGRITY and AutoSystemBoost" width="100%" align="top"><br><a href="https://github.com/krilikd-factory/KRILIKD-KERNEL"><img src="docs/assets/readme-stack-1.svg" alt="KRILIKD Kernel" width="20%" align="top"></a><a href="https://github.com/krilikd-factory/KriSUSFS"><img src="docs/assets/readme-stack-2.svg" alt="KriSUSFS" width="20%" align="top"></a><a href="https://github.com/krilikd-factory/KriZygisk"><img src="docs/assets/readme-stack-3.svg" alt="KriZygisk" width="20%" align="top"></a><a href="https://github.com/krilikd-factory/KRINTEGRITY"><img src="docs/assets/readme-stack-4.svg" alt="KRINTEGRITY" width="20%" align="top"></a><a href="https://github.com/krilikd-factory/AutoSystemBoost"><img src="docs/assets/readme-stack-5.svg" alt="AutoSystemBoost" width="20%" align="top"></a>
</p>

<p align="center"><strong>One Zygisk for both module APIs — quiet when idle, honest about its state.</strong></p>
<p align="center">🍃 <b>About 770 KB on the device</b> — with both module APIs, per-module crash protection and a WebUI inside.</p>
<p align="center">A ptrace-based Zygisk for every root manager: KernelSU and its forks (KernelSU Next, FinaSU, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU…), APatch and FolkPatch, Magisk, Kitsune Mask and Magisk Alpha.</p>

<p align="center">
  <img src="https://img.shields.io/badge/ZYGISK_API-v5-16a34a?style=for-the-badge" alt="Zygisk API v5">
  <img src="https://img.shields.io/badge/ZYGISK_NEXT_API-v4-0f766e?style=for-the-badge" alt="Zygisk Next API v4">
  <img src="https://img.shields.io/badge/INSTALLED-%E2%89%88770_KB_(arm64)-16a34a?style=for-the-badge" alt="About 770 KB installed on arm64">
  <img src="https://img.shields.io/badge/CONFIG-EVENT--DRIVEN-0ea5e9?style=for-the-badge" alt="Event-driven config">
  <img src="https://img.shields.io/badge/WEBUI-15_LANGUAGES_%2F_AMOLED_%2F_GLASS-f59e0b?style=for-the-badge" alt="WebUI in 15 languages: AMOLED, light, Liquid Glass">
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/releases/latest"><img src="https://img.shields.io/github/v/release/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Release&color=16a34a" alt="Latest release"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/krilikd-factory/KriZygisk/ci.yml?branch=main&style=for-the-badge&logo=github&label=CI" alt="CI"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/stargazers"><img src="https://img.shields.io/github/stars/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Stars" alt="GitHub stars"></a>
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/releases/latest"><img src="https://img.shields.io/badge/⬇️_Download-16a34a?style=for-the-badge&logo=github&logoColor=white" alt="Download the latest release"></a>
  <a href="UPSTREAM.md"><img src="https://img.shields.io/badge/📚_Docs-0f766e?style=for-the-badge&logo=github&logoColor=white" alt="Documentation: upstream and every difference"></a>
  <a href="CHANGELOG.md"><img src="https://img.shields.io/badge/📝_Changelog-334155?style=for-the-badge&logo=github&logoColor=white" alt="Changelog"></a>
  <a href="https://t.me/KRILIKD/3425"><img src="https://img.shields.io/badge/Telegram-229ED9?style=for-the-badge&logo=telegram&logoColor=white" alt="Telegram: Zygisk topic"></a><br>
  <a href="https://github.com/krilikd-factory/KRILIKD-KERNEL"><img src="https://img.shields.io/badge/KRILIKD_Kernel-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAA8FBMVEWkl1omZU7k05ZfWCxlcVAfNiDUrl1b06lPrJBak2kokm3U7t2f06XmxniMcjQJFAWn3syprog406dgXSSxijvCkjytll%2Fr0pIuUTPSr2LHu46SeDbSsmkmOQ2pkE%2Fhyo9SSzCigTqewXo7RxWNeVGKfUjOuoXkw3jjyog7nIBNMxph6MCAbTeCeTqXi0jErH3Vv4MAAAAMQzAQl3EMdFYNZ0sOh2UONygqx5kwuJEAHBY216UXuIoarILFmETw15RJ163Rp1QvRS0YxJTv%2B%2Fb45rIpqYMJVTkoh2qX9tV1yq8CJRpOyaUVo3sBJwBWVS7gnAaBAAAAUHRSTlP8%2F%2FL%2F%2F%2F%2Fv%2F%2F%2F%2F%2F%2F%2F%2F9v8j%2F%2F%2F%2FYun7IZ%2F%2Fpf%2BXYEWmaAy1%2F0kT%2FzSkPP8K%2Fw58fytIAv%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F39%2F%2F7%2F%2F%2F%2F%2B%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F8s%2F1USsfoAAAWSSURBVHjanddpe6JIEADg6m6uRoRg1Dgmcx87e%2B8ihyRKFEdhNcL%2F%2Fzdb3XhEJSaZ%2BhB5nlgvVdUNAvx7Pr5%2Ff%2BYLcPa%2F3av7%2B6vuTwNfMJ1SJL78FOC8x3R9sdCRuHFeD%2FyDeVaLg5IPLUrpzSuBv7F6a6JzRWElHwril%2B4rADE7OmkZxAWbARCjpVvNZj1RA3yQzd%2FphN8DURQCGifGUG82mze%2FvQR4L5q%2Fw%2FJdl3ADgxMAvnyoiGeBbyJ9MtH1JaHEqIKTKTGWemuIfbzpngW6V5t0fWkgwLcAjsFYYhHDT5p2RMBp8xNdpmEW5wYhBufEFsVw%2FoB9aJp286Ee2Da%2F5IAJOXNTkhM8zEkJvZwTl6HQmkmiBvhG55vmDdKHFLPuGSEphZQQRhnJ0wayDw9VH1r3COhezeeWLpp%2FwOI1UAkpqQD6bTxkGh6q1O6ZRkXAfhSwTae6DJGfKrgDa4Kp5FcpYB%2BC%2BGMHiNO3RPoE81OYHwTdBO6CJnjmwtBFETOOwg6gc13%2FHdNlPp279QUoCtemKMRCeBiONO0RIM4v8hcE5sR7OjQIUBjqApgeAbgCOY5qDmfyPUWLeoTE8bB1CNCWOH%2FObFuZK1HEl7WRR1FPK0EDIRwC9y3M13OXUmVOomih%2F1cTBgKpxtpg%2B4s4jg%2BBOwRis6eqFXBXIxhjCZSqmua1wDA284BsgDu5KeQ1EW9ivAGywA9xkMfA3R0CZpBtgXiiNxoNOsEQm8AajhdbgPjhoAYYxos8Zb090PiBYUwmc%2FFJRxtgWrIy9Qfr8Xh8CLQQCHDAh0CDTyyZ39sBrE%2BBhEI4BIaiA9SPgSqfrWf7ClgahIPBen0ExPEgDIi3B6gAQDIsnO0BzyP1wGIQ%2BpshmgIQ527IfPBns9l6C2RiGU6AlgQyLzoCZH4wegxEkeejcATgCMaDgLVxKxN1CzSq4CK%2FAlR1Wrp9ILKEGgD6rgDUQ4AOMX8kAFUAts0yCSQngOlFkUJ3QGMb7mw02gFMjTw5hMEpQMQQaboDLi4uKMU%2FF3wPJMzLglOASiAMMm8HtARgMW4hYMWj0UACEQK4jE8AfsoYAquVAGYS4DMQJcAGWGEFZVk%2BBQRA3S0wnlkXloVA7FriUwKrVZSIG0pWB4xwiKxkjwBrucTEkbw9ueYWYDiI2gqwyNAnHrvfAjpgEBwfFwfKDnhqBrjSYiuzpioB3GmDEAO%2FKD%2FDcCyBjlgFP6wFxgMvUjfAwj%2BJXABqB1vwToAmAjgE34Z2BdTko1ABfeoSWVjSOQFwwGUzvV2RoDbI7S0CuJWDqoL2YwB3%2B2gQeJ7aLG8xVrdVHH%2By9iqKMv8EaM7k9TLwAw%2Fg9kzYtpihWbVwAoiFDKIpsHQf6kHYtiqvBAl0HgNNXQrr0Awi%2FOkXMd1GIqOD0bZXcg1FPodHgPNGEqNK8FS8cdbGKiKb05vQ6Vw7%2B0cc5xKJT7gbx7IL5kY4TmCRpzKIcHdAGnkrPNzsIROSzsfPzsFDVnGp4QNIjIMMfc921QwBvAGrNqiexwA3sNoGT%2BaHPEnal8XxU5pT%2FIWNcyFkzPVIhhV4GVYgLTyMbMgC3EIcRLpT85zoOO80Dfha3Fj8ABcUrxp8WslIFrEI91GW4d0Yq0%2BuHeeJR93isyBMcfX4vtfPtlsQLVw83yci%2FePb4szDNo5Cm3ITr0A%2Fo9nmIkBAntysqj%2F%2FtO44f%2BLSyz7wboA9i2scFPwlCDEdLh3n2feFong3nQIfmETBNw28hJSpgrtfpF8XxYteeYq3gshxluJW9JWL3X%2Fa%2FNmXruISpgnH6pWvrCS%2BKasvXvPW5hSXSQLcJIz1fHFTfLTyL3xvLIrrBMAMAhPT65p%2F%2FtUXR5GIGzJcvy1%2B8uUbR5E82fyL3t5xFE82v4n%2FAWrbn%2FsgYH%2BaAAAAAElFTkSuQmCC" alt="KRILIKD Kernel — the kernel made for ASB and KriZygisk"></a>
  <a href="https://github.com/krilikd-factory/KriSUSFS"><img src="https://img.shields.io/badge/KriSUSFS-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAAzFBMVEVc0qyjm1wisIjl0ZMYKRkXalFYVS3Wrltcl2jc8OVWsJEGHwMQTjZocEy0hzcslHDixXim0aKPaCgoz6Ci4MzBkTxhXiWtll9GMxh24cPMu4fr05MXLQipjUuptpPRrmGUeDWJeEPRsmnfyY42RBVYTjFsXyqNeVGdgj2cwXzOuoXkw3jjyoiAbTeJfj3ErH3Vv4MAAAAPmHIGJRgPd1fQplPw1pIQo3sQh2XHmkYCGxO3lk0MOComyZouh2v3467Tt2w1RScv1qameC5WeMjoAAAARHRSTlP%2F%2Ff%2Fz%2F%2F%2F%2F7v%2F%2F%2Fyb%2F%2F%2Fj%2F9%2F%2F9%2F%2F%2F8XyH%2F%2F%2F%2BfRK3%2FpqL%2FYWlJDY8Tnv80pDwOeStIAv%2F%2F%2F%2F79%2F%2F%2F%2B%2F%2F7%2F%2F%2F%2F%2B%2Fv%2F%2F%2F1sRRXkAAAXFSURBVHjanZcJd9o6EIUtZMmKbXklhNCs3dvXtxQvxDYxJvz%2F%2F%2FTuyJCS4NAmwzksxvPpztVq6%2Bfx%2BPHjNzdYR%2F89e1eW787eDPiCdM6B%2BPImgPcB6dZDagHx3ns94D%2FkxQ%2FWeGw9xCC9fyXgX6iPLet8jDi3rJjzv85eASDvuEmPESTCiqNoGGG9WLxFbbtauwCd4yePoiErDgEf%2BuLPodxyxcwRrmXi3oqA%2BC3gOzfq%2B3AFW3VsR0ityHGuz44Czox3ZB8Z57pitSob4bqRIcSdxQ4Q%2B4BPpvjUiks07rocAk7KEhJU51J0sTsiFe8%2FDQO2xSPK2Nyv9GrVdbzxVafwmwFjpanVATEA%2BM5Xq7iv3CX1bsskBGhddo1k7QhA5pIb9%2FffHMc5ewY4e7dL79VfqbZVcsW7LIMEqdu2ZUyNDAGIPSusXTpZf77NDxVXrfBnq1Iul5J3jS9alBGOQCAE6iDE348Aaj7te97iV24Yojkh9Kp0Mt%2FPWNRIIRhr2zBkxVZEqjrn%2BhHAV9Zj18P8sKX2fL4q10vfX8qIJCAflws1Gm3H1chx9gApejk2%2BaEboX6h0AUls5cImyRoJQTlowwUwhgAxXNAydF7o5Bab4WQRoCJNSSshRCKAQ2CKio1egrgqSkfhJD0s9Y40AuAhMa40DZK9D6gPxD7gJIA7siNSD4RBBzg23wQnKJZChbm4u5ONY0Kw0EAroUsIrNEawRkO0DGHJKQ53nIGnXX5x8C7gGAQHIgX3LOsrVmFEqvs4Yk5LlqVHs3CHh4eEgJQP4zlfuMa9Z1TGsptdZNc6uZ9nOFKlDGfD4IsL4xFYIPt%2FI15xrt2plt21m2tNdSNmxpisjzO3ikDgH3Fos6RgpzEhBJSiYb6cPOZMES3wAUCwIWDgBQgFIMjFysS8yiJdrOsrqmd2hpCoaxoBU8UeHdfDEEmM%2FRfKsEBHSyrmtb9y5qadfZuiEJuu%2BLFwALAPC%2FWHNm23q2%2BhXlTNu1TGg4EgA2DgDuDYAc0H02p9YTmSS3t7OSlxAlex%2FvCLAYABhCLjBukD1jtkw2FcUmsccnWO8aOyMfRQ9YDADIBFHLcsWv4pNpErCqKBx%2BMtvI6ckJEFFSE%2BEoQNRYSTluv5oGTdXITON7xaZXJ4SImsw%2FCrjLM2qfbtZyU3UYATW%2BsyAhDggOEQYB9z3AtvnK3IoKNlVjBpHdFJtk2l%2FF%2BpgJ6oX5MMC3Oedjc6udBAXrAaxoEttcHPOikMstoHpWQgrAkmFvGRuCTIKq6AFFhd40%2BWOnqqQ%2FCEi3CjosS4agZVIVmvJlcboxHozjoqrsbQnzZ4BdCTWLIoOI0Y0Nn2EaFmRBjOavqirIplsF8%2FmBghSARmXS6RGQEBQYCChgI%2FU4ZhhSGIxJshwA8F5BrmdM1tktts9udjWlkRhUyE8kZVcSc1MGiRQHgIinBFj4HS9oBteywf5JjVP0HwnSaWIHwcbfAk73APdUQc44v63NIlBn8rboo6qagLL7hSGTp5uthCrYB6RpOvIj2o37qCnMorT9%2BhiPEvYBEeWTAI1bH1%2B7yJ68ZLCRhnAA8Dl35JrCPhZTSFgT4HQfEFkQUOL8Q9E5u%2BJ3ARNPtxFQwAXV7AG86yhiIc4MDduFuW8zHAD47PT0xvt1xPEm1x1b%2B%2FIgUA%2Fe6PU0guDmo%2FfkkOVNaPnFgif2w3%2BM%2FasSw3HiPT%2BleRefGXZOM0TmtP%2FlL4QOguTzhTdwTvQuLgts%2FVhrtpChCOHOzYX3wlHX%2B3iJHRXb1mJHeRYh5sST9OdnZc%2BboBcZ7b2LxSFFYT5PPO%2Foad3z%2FgFC%2FUIs9tOb5%2BlDzwued9kjFk8ICqPpxvP%2B6JEHVjgOrNgjhEj%2FeuH98UMXrECHPOaTd2ziveapDW5iNqg%2BH%2BdCNvG8Vz43et5XMyrmihWDxf%2F%2B0bcfWKwoLi%2B8Nz58exMgLife25%2FegTie%2FvPn%2F0JBPW8UfNeqAAAAAElFTkSuQmCC" alt="KriSUSFS — lean SUSFS root hiding for KernelSU"></a>
  <a href="https://github.com/krilikd-factory/KRINTEGRITY"><img src="https://img.shields.io/badge/KRINTEGRITY-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAA8FBMVEXUrl7j1Zuimltm0KpgVCmLbjIdMhwfZkthlWgwknBZspU106aO7M1cc1Th%2BueuiDqf2J8IDgVp5sGsr5JgXSTaxXk1SzJEPBuul2EqqoXJu4jr0pLDlD4gNAykiknUsmTTs2qSeDSLeULhy49SSzCOeUyggjyfwnt8ZyvOuoXjyog8RxJNMxqAbTeFejrVv4PkxHsAAAAINicCKBwQl3EBLCLQplUpxpjx1pMu1qYquI4QpHrHmkgOh2X346lP1q8LdlfpxXYQRTQMZ0sYtIkbyJdQ47hLyqYAJwACGxG1lUvSxpHszIMRUzoMg10WrIJRh2FEAAAAUHRSTlPx7%2F7%2F%2F%2F7%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2Fr%2FyL%2F%2F1%2Fq%2F%2F8i%2F%2F%2Bf%2Bkepo2Ca%2F2gMFLD%2FkzQ8SAoOe0i1Av%2F%2F%2F%2F%2F%2B%2F%2F7%2F%2F%2F%2F%2B%2F%2F7%2F%2F%2F7%2F%2F%2F%2F%2F%2F%2F8s%2F%2Fz%2F%2Fv%2F%2F%2Fz08r0YAAAWGSURBVHjanZcLQ6JMFIaHYbippKRZue5u7fXb%2Fa47gCBqCGYCYv3%2Ff%2FOdM6DhJa19yyLofeacMxdmyK%2Fj%2BvnzxD%2BQo0%2Bv3vn%2Bu6vfBnwFuyQB4utvAazPYJeHQxkQN9bbAf%2BCrzUMG41w2Mpz6eaNAEy%2BFYbnDdA5IqL%2Frt4AQLsUDmVZroHg11BuRdHHr68EfCmSD2VZbwvpshx68kUU3fz1GsDnInls3ZTuQJKJUSwQcXFzEvBDEsmD3dB0SiIQobpmAMLzMI%2Bro4AieWHXl3d3vWwAyojvUxMQC8%2F7vocgB5Ovof3OpwoFKTT3%2FZyatYXIg5CbL4cBkPxdqw52WdfBTjXOmcLgm%2FMu9fNIN2qLsD6XCSAOAH5AwVoPD%2BfgNyi0bvI4jm2VUtWGC24SP6JICOved0Bc7QCu3hV28C%2FQv4zRZUM3%2BLlpIysmeUkIPY8Ssi4FWdslufTXIH4KFu52wQ7KierymPMsj8yCMJzLiPh7A8Dm62AXfhOqzzlX7TYk4rdaPvQktW24RXNiXtcWiKjPdSBsANIdtg7%2BMFwY0Cy0nmIdfKlx1jhv4VhgKURBooEWCMBi4d0TUgFg%2Bw8PD6FIwISyQ0nRfnYGs6nVgqplKnRKREwDCCjvfrANQMEQggAgARvHMNrPGjJOyBb0PrWxDHQaBPX6HkAqASKArgAUzXsgnNMhHSCgS6AKgVcHbQP8%2BjoAerfkBcCTGwsvqOmyJ8tBUAA4wRwCxB4AQGkCrQddiABJ8jz4Rz1VNbjYACjJpteCEOwBcIRcz5aSiYBlAQhSUFABMJJpEALe2gYM69i5Qa29XLZNBPhLEUGcpnEZQRMAZrvXa%2BtI2AOgvGuK05dVAEEcBxXAJ3xOneuXAIHGKL3kVYBtl4AxAvilonQ15%2BkedSgCR%2FNhGApAywsm194kTSd4AQAFAdANq0dn9HQQUN8CLI3pdDpxHMdwJpOJsQMAwtMBQLAB9PLoQgfC1DHAPtGzcV%2BxXQQMCgBoD%2BAVAGxH7eJySkUQonnwqyKCgQCMXgDcbwCuzWACEapBFmAfN5ntqm8AuEAQiIGuD8DPbPC77jNgdBjwtAYAwXZTW3T7GMqXunbhB0AsAKOn0VEAdyENN1VhZDXV1HVt7hb3N4DRHsDz5vfPAJGG%2BqnLmMrUMvwNwDkIGFYALn5hIZjJsHzib3G%2FAhi%2FFIG7kc1omyqX9vOd4wDohdk2QP3UVpi6DVidBoDBhn6DT8rOxiwtrsWnBCDB2QHUtyKwSylnA2ZX9AxwtgD50KtjDUYzP%2BcVvwCkxWVaAMYCgKoALnJsfw4ALc93I7hsS0KmAIwBMCkB%2FQpA%2BJ8Ba3%2BKEawB6S6gWQXM5wIw2wdcZrjPMVl3E4GzD4jmG0BUTUEAKE4qtSziSUC0D8ApNWaquluDfhVwIQuAoxFSDKQKQMmERHdySmOx0Dl6VgFYHyNE3BtLVK%2B7JqQCwBTcKSkAUHviuQELZdbv31rPWxyrA4jvgT4WC0A3FhscXBsLAHgvFViQusVzDda4%2Frc%2Fra1NVtKBUunQEDSlTWcgbbWKVQTgfObwY7XqFs9Zs9%2FsJLu7NCv5QAZUn82m08fHaYngrA2TkeOOicczcU%2FTlGbzj8Q6sE9M3n%2BgGTWwQpPJFBkrlUhjRY1XKw3NgJ4K%2B%2Fvkha0uIODVZ4xKxGwGETDGV4VbwwW%2B2byt2nf3yhaWokBMJo9IMBnX0I12eL9kkLx1dLduWf8MYDHfBKEV9vL1lHUs6%2BR5IUkwD31didIt7LdJ8qojT1kKgSiFb7dv75NXH7qSDsWNxEY6vNw6yVtObZbVgVGnb%2BwHkj91bkyS26IUkPz4UPKnj75FKejgheRfc%2FhOOoD40El%2B%2F%2FQOiOP2X7%2F%2BB3zK0M8bUXmtAAAAAElFTkSuQmCC" alt="KRINTEGRITY — Play Integrity, keystore attestation and root hiding in one module"></a>
  <a href="https://github.com/krilikd-factory/AutoSystemBoost"><img src="https://img.shields.io/badge/AutoSystemBoost-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAAwFBMVEVip52d5%2BEXa1gnnJISlHJo4NdSZGCUqaVg07Uy0bIKExDW3%2BhhhnyMxrfRoPXp2KD9cZcrQz0AVVX%2B12mopdLkiKE%2Fw8CDh28AAAALKiQONCz2%2BPcJKyTk6%2BkKIx3O2dVu18oAVQC4x8IJGRRSysMNMyswuLiouLNMWFSL5NUVQTgnpqgIJB6JlpLT4dzX5%2BQIZkw0WFKu6%2BUqOTN4iYWxwrvHycgzhXBRtK1ndnGx19AzSERWaGNHxLiYp6OS2M8%2B2Tc%2FAAAAQHRSTlP%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F8D%2F%2F%2F%2F%2F%2F8A%2Fv7%2Fu%2F%2F%2B%2F%2F8D%2F%2F%2F%2Fu%2F%2F%2F%2F%2F%2F%2B%2F7v%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2FjDxDrwAABBZJREFUeNrtl%2Bl2ozgQhUusXrCTdJKZBgZBQxKWBGPM4gUM7%2F9WXQLbGBvndM%2FyZ07uObFkVPdTSciSAt%2F%2FoeAL8L8E%2FPj%2B41wX3%2F6LDD7%2B%2Bkyvr6%2Bftn98gNqTdqHhR%2Be6AJyzVEpVLWiLm1HDgKYnqnFA6romEKu07Vv7NUCbKeXIVNdXvu8TRNCh7IcBh4FqQHS9AViWJRJQtRuIW5MI2L0RtX7rxToRtE8B3Uyz%2Fo3Q92vmt%2FyV3xG024DOL5FI1yU4%2BFcoQmJ18E3C0BooVphAyJHGzgawIuKLOLwWYGAJ4QBW%2BtSz%2FNbPtH97s0AdIsDAEoxX%2FlSXofPvx28oMRjKAQaWMBBfN475M%2F%2Be%2BfkXRR0gDAC42ie6cdn%2F2%2FsbDP0m4NIfaBLxV7p%2B5X%2FnxfjXAEAsnEO2ADv%2FO4rfgHY9DXDlD4hv%2BZF%2FBPxxAPA8%2F94HaCfAuT%2FQYt8X69oS9%2FvNpu266Z4JiiAIPgOwRpWtn3rTCphaM4rbxMeojnAOwMpDXMpTEkWRofdkGNHOftqBFAdN3BUAP4oydc2jbwc7VsyAh4UesUxmh5bIrlIpUKnaAXDT0mKwe33yAs%2F8wsjiBZ0I%2FGgvbM6aIzeN1XanQwB9SM1%2BwvpOmAn4DARDN3b6QsB0eP4ixt5qtAWkUTvKTjrwugCMIwhgNoWAkF4IypQoA7i48xh9RYIgCwJGLYAXhMVOwDkQYHEZZeghVSE1TKaFuYjwb8Hqhsxhj1xmgIyZcrMdZ%2BN8LLNTJIY1gabhOVCZefstn5tHrTn84NbmeqkAt7Sz5RqUJWcfm6fzaUuyo60DsSl7SpWZ%2BfT53rQbZWvI7RwU2waOW8umu0Ypbt622tPpfG7mbrX1bFuj4MRZ6kycRL6%2Fv88zZnftqem6bma7rp3neYYFK8kuyxo8%2BufyxJlQ2U1wDlRHU6qwnEjP988PD95WCau7u8c7txXx62NtJZIwVUov8Z7mT0kihZWk0nYdOFoZVmFVeaqDuUwKBig8TypLmRBRlkrJkySsiROUQ5OtLMsVYHS3Hzi4FrdpKIfpViqKu8fHPycOagKiKJZN1cEqJJ6EUVWYSrFG6cWujA%2BSogmQw8zdbkuP5VCLM09ita3iymGIHZRekahHd39bbyhUnSRJgSRFHqFm9YwVgJAiSZI24hB8fS6ccqE4Lfx4PBIJYUMfj8drzaFdtwPb%2BunwPYYt12gTGUEcMQBHD%2BNU%2B%2Bc0vTpY2FtxqBMsOX4%2FarQHnltiBvhYvTofKdDrg0FtXi23XHKNWKk69OL4Ow4X6I37FV6PGjO6A027cdOibCXeInym07vv5uC3CGceNoSzVfF7dmb9Wxn0rzgfrXq329s6v%2BS2%2Bpev%2B%2Be3%2B2%2FfhqpXd%2F6v%2F5m%2BAEw%2FAWtlqKSwIQCZAAAAAElFTkSuQmCC" alt="AutoSystemBoost — the module KriZygisk and KRILIKD Kernel are built for"></a>
</p>

## ⚡ What is KriZygisk?

KriZygisk injects into Zygote with `ptrace`. It loads **Magisk Zygisk API** modules (such as LSPosed) and **Zygisk Next API** modules (`zn_modules.txt`) from one implementation. It can also replace Magisk's built-in Zygisk.

🌱 **Where it comes from.** KriZygisk is a fork of [NyaZygisk](https://github.com/HSSkyBoy/NyaZygisk) v2.6 by NkBe (HSSkyBoy), itself a fork of [NeoZygisk](https://github.com/JingMatrix/NeoZygisk) by JingMatrix, which grew from the open-source Zygisk Next by Nullptr and 5ec1cff. Most of the injection core is their work; authors and ported changes are named in [UPSTREAM.md](UPSTREAM.md#upstream-authors).

What it adds:

> 🛟 **Keeps your phone booting.** If a module crashes Zygote or system_server, KriZygisk turns off only that module until reboot; the rest keep working. If boots still fail twice in a row, the next one starts without Zygisk.
>
> 🚪 **Works with the KRILIKD kernel.** With the kernel's exec gate, Zygote is caught right as it starts, without tracing init all boot. With SUSFS, unmounting is left to the kernel and not done twice.
>
> 🎯 **You choose where modules run.** Any module can run in all apps, only in chosen ones or in all but chosen ones, without a reboot. New modules can get a trial run first, and a module file changed without an update is held until you allow it.
>
> 🔎 **Transparent.** The WebUI shows whether every module loaded, why one is off and what it costs per app. The Action button prints one result and a short summary, a 10-second check gives one verdict, and a crash report takes one tap.
>
> 🍃 **Small and quiet, with nothing cut out.** About **770 KB installed** on arm64, measured in every build ([docs/SIZE_PLAN.md](docs/SIZE_PLAN.md)). Module code stays in memory that apps share, an app start does less work, and changes arrive through inotify, with no polling and no timers. No size or speed ranking against other providers is claimed until it is measured ([docs/perf](docs/perf/README.md)).
>
> ⚡ **Follows your root manager at once.** Under KernelSU, APatch and Magisk a changed root grant or umount setting reaches the next app start, without a reboot.
>
> 🤝 **Built for ASB.** AutoSystemBoost recognises KriZygisk exactly and reads its real state.

KriZygisk is the Zygote layer of [five projects](https://github.com/krilikd-factory) that work as one system by one rule: one owner per surface. [KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL) carries SUSFS and the exec gate, [KriSUSFS](https://github.com/krilikd-factory/KriSUSFS) drives SUSFS to hide mounts and paths and owns `uname`, KriZygisk runs Zygisk, [KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY) owns the attestation properties, and [AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost) tunes performance, power, thermals and the network. Each also works on its own where its requirements are met.

## 🎛 WebUI

<p align="center"><img src="docs/assets/webui-en.jpg" alt="KriZygisk WebUI: Overview, Settings, Device and Apps, sample data" width="100%"></p>

- **Overview.** Monitor, Zygote and daemon state and KriZygisk's own memory use; the modules labelled `Zygisk` / `ZN` with targets, companions, state and cost. Tap a module to choose the apps it runs in. After an update it offers **Apply**; in safe mode, **Try again**.
- **Settings.** PLT hook engine, DenyList mode, anonymous memory, custom linker, Release init after boot and crash protection.
- **Device.** ROM, kernel, ABI, hiding mode and the ASB module (version and state, read only); log to dmesg; *Save report to Downloads* and the 10-second check; the median app start time and how many sampled starts skipped the daemon; the `config.prop` watcher.
- **Apps.** The exclusion list (search and filter; apps sharing a UID are grouped, apps that need a restart are marked), **Zygisk only** (`zygisk_only=1`: no Zygisk Next module, hook or companion in processes started afterwards), **Trial run for new modules**, **Experimental** (ZN in native services and the init bridge, folded; it opens when one is on) and **Find the crashing module**. A *Restart app* mark follows the app's real processes: it goes away by itself once the app has restarted or stopped, and comes back if the app still runs on the old setting.
- **Theme and language.** Dark (AMOLED), light or Liquid Glass, and one of 15 languages, from the header: Russian, English, Ukrainian, German, Spanish, French, Italian, Portuguese, Turkish, Indonesian, Vietnamese, Japanese, Korean, Simplified and Traditional Chinese. Russian and English are built in; every other language is a file of its own that is read only when you choose it. Until you pick a theme the page follows the system.
- **Motion.** The status lamps breathe, the badge sends out a ring, cards arrive one after another. It is opacity and transform only, stops with the system's reduced-motion setting, and costs nothing once the page is closed.

Settings are stored in `/data/system_de/kzd/config.prop` and apply to apps started afterwards. Status is read when the page opens and when you tap Reload; nothing refreshes in the background, except that while a *Restart app* mark shows on the open Apps page, the app processes are read again every 2.5 s.

## ✨ Highlights

| Area | What you get |
|:---|:---|
| 🧩 **Two module APIs** | Magisk Zygisk API v5 and Zygisk Next API v4 (inline hooks via Dobby, PLT hooks via YukiPLT, ByteHook or LSPlt, companions), plus HyperOS Runtime API v1. |
| 🎯 **Modules by app** | Tap a module: all apps, only chosen apps, or all but chosen ones. It applies at the next start of each app, no reboot; app clones (user 999) and work profiles follow the main app. A module switched on in the manager is served at the next app start. |
| 🛟 **Crash protection and boot guard** | A module that crashes Zygote or system_server is turned off until reboot, found by its library's build id. After 2 boots in a row that did not complete, the next boot starts without Zygisk (safe mode). Both on by default. |
| 🛡 **Safer modules** | Trial run for new modules, an integrity check on each module's library, a search for the module that crashes a chosen app. A module that throws a C++ exception no longer takes Zygote or the app down, and one with C++ thread-local objects no longer makes Android abort the app. A companion that hangs is ended instead of piling up root processes, and a slow one is waited for. |
| 🔎 **Per-module status and cost** | Loaded, Failed to load, No entry point, Rejected (with the cause), Off until reboot, Off, Sleeping at its own request, or held by the integrity check or a trial run; load time per app (`+N ms`) and a memory estimate (`~N KB`). |
| 🚪 **KRILIKD exec gate** | On a KRILIKD kernel with `CONFIG_KRILIKD_EXEC_GATE`, Zygote is caught right after `execve()` and init is not traced. The kernel lets a held task go after 3 s; other kernels work as before. |
| ⚡ **Root settings at once** | The daemon watches the root manager's own policy file and drops its cached answers when you change an app's profile, so the next app start already follows it. Nothing is polled. |
| 🫥 **Hiding** | Mounts, memory map, linker, tracing, sockets and properties: KriZygisk cleans up its own traces and the modules' at every app start. What exactly, and which list to use: [Hiding](#-hiding). |
| 🧷 **KernelSU + SUSFS** | The kernel unmounts; KriZygisk skips its duplicate Zygote unmount and namespace switch. **Kernel hiding** on the Device tab switches between Auto and Off. |
| 🚫 **Exclusion and DenyList** | An app on the exclusion list never loads a module, with optional unmount. For the manager's DenyList: Ignore, No modules or With modules. Module mounts made after boot are detached in apps meant to be clean. |
| 🪶 **Small on disk** | Installed: about 770 KB on arm64 (armeabi-v7a ≈600 KB, x86_64 ≈820 KB, riscv64 ≈625 KB), 80 KB of it the WebUI's languages; the release ZIP for all four ABIs is ≈1.2 MB. CI checks every build against a size budget; each step is listed in [docs/SIZE_PLAN.md](docs/SIZE_PLAN.md); no feature removed. |
| 🔄 **Updates without a full reboot** | On KernelSU and its forks an update over an earlier KriZygisk goes live through the manager's hot install; the WebUI offers **Apply** — a userspace restart of about 20 s instead of rebooting the kernel. Over another Zygisk, or elsewhere: reboot as usual. |
| 🍃 **Light when idle** | Config and crash reports are watched through inotify, no timers. 1 of 16 workers stays when idle, freed memory goes back to the system, and the daemon starts no helper tools (on KernelSU, one SUSFS version check). An app that no module is scoped to starts without asking the daemon, and an app start reads its memory map twice however many modules it loads. A broken or half-written config keeps the last good list. |
| 🧰 **Diagnostics** | Action button (with Boot and Kernel rows), 10-second check, a report in Downloads on tap (without the exclusion list), `events.log`, the console log of a previous boot that did not complete from pstore, optional logs to dmesg. |
| 🧪 **Safe resetprop for OnePlus** | Automatic on a supported OnePlus, once per boot. Four allowlisted properties, a device gate and a boot gate; nothing on other devices. |
| 🎨 **WebUI** | Four tabs, switched-on settings first in every group; dark AMOLED, light and **Liquid Glass** themes; 15 languages, each read only when chosen; status lamps that breathe; no background refresh. |
| 🤝 **ASB integration** | A documented read-only status interface for AutoSystemBoost's device page and `asbdiag`. |
| 🛡 **Fail-safe install** | One Zygisk at a time: the installer stops, and changes nothing, when another implementation would run next to KriZygisk. Files that removed Zygisk implementations left behind are cleaned up. |
| 📱 **Root managers** | KernelSU and its forks — KernelSU Next, FinaSU, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU and others (including LKM late-load and emulated soft reboot) · APatch, FolkPatch · Magisk, Kitsune Mask, Magisk Alpha · `arm64-v8a`, `armeabi-v7a`, `x86_64`, `riscv64` · Android 7.1+ · HyperOS `hyos_spawner`. |

Sources and tests for every item are in [UPSTREAM.md](UPSTREAM.md).

## 🆚 How it compares

| | Zygisk Next | [**NyaZygisk**](https://github.com/HSSkyBoy/NyaZygisk) | **KriZygisk** | NeoZygisk | ReZygisk | MeowZygisk | ZNNext |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| License | closed | **GPL-3.0** | **GPL-3.0** | GPL-3.0 | AGPL-3.0 | GPL-3.0 / AGPL-3.0¹ | GPL-3.0 |
| Magisk Zygisk API | ✅ | ✅ v5 | ✅ v5 | ✅ v5 | ✅ v5 | ✅ v5 | ❌ |
| Zygisk Next API | ✅ | ✅ v4 | ✅ v4 | ❌ | ❌ | ❌ | ✅ v4 |
| HyperOS Runtime API | ✅ | ✅ v1 | ✅ v1 | ❌ | ❌ | ❌ | ✅ |
| Both APIs in one module | ✅ | ✅ | ✅ | ❌ | ❌ | ❌ | ❌ |

This table is based on the one [NyaZygisk published first](https://github.com/HSSkyBoy/NyaZygisk/commit/729360dd6f3d2150b9a9a35d28506e5848c67e00) (18 October 2026). KriZygisk inherits both APIs and the HyperOS runtime from NyaZygisk, its direct parent.

Android 17 and 18: CI runs the full emulator check on API 28, 30, 33–36, 37.0 and 37.2 (30, 33, 34 and 35 required, the rest experimental), including Android 17 QPR2 with 16 KB pages and ZN modules built for 4 KB pages. 40 Pixel 8 builds, from the Android 17 betas to 17 QPR3 Beta 5.1 plus Android 18 Beta 1, are checked from their system images, and a weekly CI job reads the newest betas; GrapheneOS 17 QPR2 is matched against its source. Neither 17 QPR3 nor 18 has run on a phone yet. Evidence: [docs/A17_EVIDENCE.md](docs/A17_EVIDENCE.md).

KriZygisk loads ZN modules in Zygote, its apps, system_server and HyperOS's `hyos_spawner`. A module for another native service (a `zn_modules.txt` target such as `name=surfaceflinger`) is loaded there once you turn on *ZN in native services*, see [Opt-in](#-opt-in-off-by-default); until then it is only listed.

MeowZygisk (source read, not run on a phone) is a ReZygisk fork that keeps the module id `rezygisk`. ¹ Its `LICENSE` file is GPL-3.0, its README and NOTICE say AGPL-3.0.

## 📋 Checked on

Only runs that were recorded; a device is added from a report (`diagnostics.sh export` or the BTI probe), never from a guess. Unknown columns stay "not recorded".

| Device | Firmware | Root | Kernel | Date | Result |
| :--- | :--- | :--- | :--- | :---: | :--- |
| OnePlus 15 | Android 17 (API 37) | not recorded | not recorded | 2026-12-04 | BTI probe only: inline hooks of ZN modules work on BTI-guarded libc pages, no port needed. A full KriZygisk run is not recorded yet |
| Emulator x86_64 (google_apis), CI | Android 9, 11, 13, 14, 15, 16 (API 28, 30, 33, 34, 35, 36) | Magisk 31.1 (live setup, its own Zygisk off) | emulator kernel, ptrace mode | 2026-12-07 | every check of `tools/test_modules/e2e.sh` passes (Zygote injection, Zygisk API, ZN inline and PLT hooks, DenyList, exclusion list); API 28 and 36 are experimental in CI. The launch time, status.json, SELinux and Zygisk only checks are not part of this run |
| Emulator x86_64 (google_apis, google_apis_ps16k), CI | Android 17 (API 37.0, 4 KB pages), Android 17 QPR2 (API 37.2, 16 KB pages) | Magisk 31.1 (live setup, its own Zygisk off) | emulator kernel, ptrace mode | 2026-12-08 | every check of `tools/test_modules/e2e.sh`, launch time, status.json, SELinux and Zygisk only included; on 16 KB pages with ZN modules built for 4 KB pages; experimental in CI |

Not covered yet: arm64 in CI, KernelSU, APatch and SUSFS outside a phone. A report from another phone is welcome in the [KriZygisk issues](https://github.com/krilikd-factory/KriZygisk/issues/new/choose).

## 🚀 Installation

| Step | |
|:---:|:---|
| 0️⃣ | Remove any other Zygisk provider (Zygisk Next, NeoZygisk, ReZygisk, MeowZygisk, BreZygisk, YukiZygisk, OnyxZygisk, ZNNext) in your root manager and reboot; turn a built-in Zygisk (Magisk, SukiSU Ultra, FolkPatch, YukiSU) off. |
| 1️⃣ | Download the release ZIP from [Releases](https://github.com/krilikd-factory/KriZygisk/releases/latest) (or a fresh build from [CI artifacts](https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml?query=branch%3Amaster); use `release` for daily use and `debug` only to collect logs). Each ZIP has a `.sha256` file; a release ZIP also carries a GitHub build attestation: `gh attestation verify <zip> --repo krilikd-factory/KriZygisk` proves it was built by this repository's Release workflow (no key of ours is involved). |
| 2️⃣ | Install it from your root manager: KernelSU or any fork (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU…), APatch/FolkPatch or Magisk/Kitsune Mask/Magisk Alpha (on Magisk, built-in Zygisk must be **off**). |
| 3️⃣ | Reboot, then check the card: `🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote ✅`. |

Installing the whole stack? Go from the bottom layer up: [KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL) (boot once), [KriSUSFS](https://github.com/krilikd-factory/KriSUSFS), KriZygisk, [KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY) and [AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost), then a reboot. Only the kernel has to come first; the modules find each other at boot, so their order is not critical.

| Requirement | Minimum |
|:---|:---|
| Android | 7.1 (API 25) |
| Linux kernel | 3.8 (`PTRACE_O_EXITKILL`); below 4.4 not tested. Without `memfd_create` (before 3.17) modules are served from an unlinked file in the work directory |
| KernelSU and forks (Next, SukiSU, ReSukiSU, YukiSU…) | kernel 10940, ksud 11425; forks on their own version scale are supported |
| APatch, FolkPatch | 10762 |
| Magisk, Kitsune Mask, Magisk Alpha | 26402, built-in Zygisk disabled |

> [!IMPORTANT]
> **One Zygisk implementation at a time.** While another implementation is enabled — Zygisk Next, NeoZygisk, ReZygisk, MeowZygisk, BreZygisk, YukiZygisk, OnyxZygisk, ZNNext, any module that ships a Zygisk daemon, ptrace injector or `libzygisk.so`, or the Zygisk built into Magisk, SukiSU Ultra or FolkPatch — the installer stops and changes nothing; one that is installed but disabled gets a warning. On YukiSU, switch its built-in YukiZygisk off, or YukiSU disables KriZygisk at the next boot. **Remove the other one in your root manager and reboot before installing KriZygisk.**

At every install the installer also removes what removed Zygisk implementations left behind: entries named `*zygisk*` that no installed module owns, in `/data/adb`, its boot-script folders and `/data/system_de`. It prints each removed path; whatever it cannot remove is listed in `/data/adb/krizygisk/leftovers`.

> [!NOTE]
> **Own module id.** KriZygisk is installed as `krizygisk`. Earlier versions used `zygisksu`, the id of Zygisk Next and its forks, and tools that go by the id listed KriZygisk as one of them. Updating such a version needs nothing extra: the settings stay, the old card disappears after the reboot, and the two never run together.

## ⚙️ Settings

### ⚗️ Default options

A first install writes the concealment keys to a new `config.prop`; an update keeps your saved settings, and a key missing from `config.prop` means off (except the three noted below, whose default is on). A first install leaves *Anonymous memory* off and turns *Custom linker* on; why: [docs/perf](docs/perf/README.md#why-the-defaults-stay-as-they-are-k14).

- **Anonymous memory** (`anonymous_memory=1`, off on a first install) turns module mappings in `/proc/self/maps` into anonymous ones. Each process that runs modules then holds its own copy of them instead of sharing one, so leave it off unless an app that must run modules also checks its maps; an app that must not see KriZygisk at all belongs on the exclusion list, where no module loads. If the system UI fails to start or the card shows `🛰️ Monitor ❌`, turn it off first.
  - The replacement is cut from a memfd named `jit-cache`: one memfd for the whole process, mapped `MAP_SHARED`, with a VMA name on the executable view only, which is line for line the shape ART's own JIT cache has in `/proc/<pid>/maps` (`runtime/jit/jit_memory_region.cc`; the lines it was matched against are in `UPSTREAM.md`). A policy that refuses an executable memfd mapping is found before anything is published and the old anonymous replacement is used instead. `memfd_cover=0` in `config.prop` forces that path; there is no WebUI switch, because the cover is the better shape wherever it is allowed and falls back by itself where it is not.
- **Custom linker** (`custom_linker=1`) loads modules with the built-in ELF loader, so they never enter the system linker's solist. It falls back to the system linker when needed.
- **Release init after boot** (`detach_init_after_boot=1`): once Zygote and system_server are up, the monitor stops tracing init and watches the injected Zygote through a pidfd; if Zygote restarts, init is traced again. Not used with the exec gate.
- **DenyList apps** (`denylist_mode=2`, the default even when absent) and **Unmount for excluded apps** (`exclude_unmount=1`, also on when absent) are written out so the WebUI shows them: DenyList apps have their mounts reverted and keep loading Zygisk modules; excluded apps have their mounts reverted and load none.
- **spoof.prop properties** (`spoof_props=1`) applies the template placed in the work directory once per boot. It rewrites verified boot, vbmeta and bootloader keys, which some ROMs' OTA or TEE checks object to: turn it off, or edit the list, if an update or attestation stops working.

### 🧪 Opt-in, off by default

For special cases. Each one can be turned on and off again without a reinstall.

- **ZN in native services** (`zn_services=1`; WebUI: Apps → Experimental). A Zygisk Next module whose `zn_modules.txt` names a native service (`name=surfaceflinger`, `path=/system/bin/...`) is loaded into that service as well as into Zygote. The monitor stops the service right after its exec, loads the module through the target's own linker and lets it run; Zygote, app_process and init are never treated as services. Takes effect at the service's next start; the file plan the daemon gives out is empty while the switch is off.
- **Init bridge** (`init_agent=1`; WebUI: Apps → Experimental). Instead of tracing init with ptrace for the whole boot, the monitor loads a small resident `libsys_bridge.so` into init once; init then reports each exec of a watched program over a socket, and the monitor attaches only to that child. If the bridge cannot be placed, the monitor traces init as before. Applies from the next boot; not used with the KRILIKD exec gate.
- **spoof.prop** (`spoof_props=1` in config.prop, no WebUI switch; the exception here: a first install turns it on, an update keeps your value). The editable property list in `/data/system_de/kzd/spoof.prop` (a template is placed there on install; an existing one is kept) is applied once per boot after boot completion: verified boot, vbmeta and bootloader keys. Only keys the ROM already has are rewritten, and only when the value differs: an absent key is never created and no vbmeta digest is generated (created keys such as `vendor.boot.verifiedbootstate` or `ro.boot.selinux` would be a set no stock build carries). Nothing is written in KriZygisk Safe mode. Such keys can upset OTA or TEE checks on some ROMs: then turn it off or edit the list. The fixed OnePlus profile (`safe-resetprop.sh`) is separate and unchanged.

## 🛟 Crash protection, boot guard and diagnostics

- **Crash protection** (on by default, `crash_protection=0` turns it off). When Zygote or system_server crashes inside a module, the daemon reads the tombstone, finds the module by the ELF build id of its library and turns **only that module** off until the next reboot; the WebUI shows a banner. Strict on purpose: only Zygote and system_server, only the crashing frame (or the first frame past libc for an abort). A C++ exception that a module lets out of a callback is caught instead: the module is named in the log and gets no more callbacks in that process. That covers modules on KriZygisk's own linker, not riscv64; one that fell back to the system loader still aborts.
- **Boot guard** (`boot_guard=0` turns it off). After 2 boots in a row that ran KriZygisk and did not complete, the next boot starts without Zygisk and keeps the evidence of the failed boots. It stays in safe mode until you tap **Try again** in the WebUI or reinstall.
- **Module results.** Each module shows *Loaded*, *Failed to load*, *No entry point*, *Rejected*, *Off until reboot*, *Off* (switched off in the manager), *Sleeping at its own request* (it created `zygisk/dormant`; deleting the file wakes it at the next app start), or held by the integrity check or a trial run. A rejected module says why: *API version* (outside 1–5), *not registered*, *incomplete* (typical of a module made only for another Zygisk), or its entry threw. Ordinary app launches make no extra request for this.
- **Safer modules.** *Trial run* (off by default): a new module stays out of system_server for its first boot and is let in if nothing crashed. *Integrity*: if a module's library changes while its version does not, the module is held until you tap **Allow**. *Find the crashing module*: pick an app, and KriZygisk narrows the suspects down by halves to one module or to "not a module", then undoes every step.
- **DenyList apps** (`denylist_mode`): *Ignore*, *No modules* (unmount, load nothing) or *With modules* (unmount, load modules; the default). KriZygisk's own exclusion list does not follow it: an excluded app never loads a module, whatever this setting says. *Unmount for excluded apps* (`exclude_unmount=1`) adds KriZygisk's own unmount for apps nothing else unmounts. To keep a module such as `zygisk-detach` in an app (Play Store), put that app in the root manager's DenyList with *With modules*, not on the exclusion list.
- **Action button and report.** One result line, a summary with a marker per row (`+` ok, `!` warning, `x` error, `?` unknown, `-` not applicable), *Boot* (how long post-fs-data blocked, when Zygote was injected, when the boot completed) and *Kernel* (KRILIKD caps, exec gate yes/no) rows and the `system_server` modules, no log lines; it exits 1 when something is broken. *Save report to Downloads* saves an archive only when you tap: status, the KriZygisk log and the previous boot's Zygote and system_server crashes, without the exclusion list. When a boot does not complete, the next one keeps its console log from pstore (local, root only).
- **10-second check** (Device tab): one verdict, ok, warning or fail, and its reason, from the checks KriZygisk already runs.
- **events.log** keeps load failures, crash-guard stops, trial runs, integrity holds and culprit-search steps, capped at 32 KB; ASB reads it.
- **Log to dmesg** (`dmesg_log=1`, off by default) copies key daemon events into the kernel log, so they survive a crash.

## 🫥 Hiding

An app should see an ordinary system: no module mounts, no foreign library in its memory, no stray sockets. KriZygisk cleans up its own traces and the modules' at every app start. Nothing runs in the background for it, and most of it needs no setting.

| Where a trace could stay | What KriZygisk does | Setting |
|:---|:---|:---|
| 🗂 **Mounts** | Removes root and module mounts from apps meant to be clean: everything under `/data/adb`, module images, and binds in vendor folders such as `/my_product` that the kernel's own list misses. A mount made after boot is detached too. | DenyList, exclusion list |
| 🧠 **Memory map** | KriZygisk's library unmaps itself once its work in the app is done; it stays only while a loaded module still needs it. Module memory gets a new neutral name at every boot. | always on |
| 🎭 **Module code in memory** | Makes the mappings of modules look like the runtime's own JIT cache. | *Anonymous memory*, off by default: costs memory |
| 🔗 **System linker** | Modules go through KriZygisk's own loader and never enter the system's list of libraries. KriZygisk's own entry is removed from it, and so are its marks in the CFI table. | *Custom linker*, on by default |
| 🧵 **Tracing** | init is released after boot. With the KRILIKD exec gate it is never traced at all. | *Release init after boot*, on by default |
| 🔌 **Files and sockets** | Extra descriptors are closed before the app's code runs, and `/proc/self/mountinfo` keeps an untouched timestamp. On KRILIKD 6.12 kernels apps do not see KriZygisk's sockets in `/proc/net/unix`. | always on |
| 🏷 **Properties** | Rewrites a short list of boot-state properties, only those the ROM already has; none is ever created. | `spoof_props`, [Default options](#%EF%B8%8F-default-options) |

**Which list for which app**

| You want | Do this | Result |
|:---|:---|:---|
| The app must not notice anything | Put it on KriZygisk's **exclusion list** (WebUI → Apps); *Unmount for excluded apps* stays on, as by default | mounts removed, no module loads |
| The app needs a module but must not see mounts | Only the root manager's **DenyList** / **Umount modules**, with *DenyList: With modules* | mounts removed, modules load |
| The app needs root | Nothing: grant root as usual | sees root and module mounts |

A changed list applies when the app starts next. Force-stop the app so that no old process is left.

> [!NOTE]
> **What it does not do.** It does not lock the bootloader, replace hardware attestation or pass Play Integrity for you, and it cannot hide what another module leaves behind. Checks inside apps change, so no result is promised for any particular app.

### 🧷 Kernel-level hiding (KernelSU + SUSFS)

On a KernelSU kernel with SUSFS (KRILIKD, for example) the kernel already unmounts module traces in every app on the manager's "Umount modules" list, at the moment the app gets its UID. KriZygisk then keeps `kernel_umount` on and skips its own Zygote scan, unmount and clean-namespace switch for those apps; what the kernel does not cover (its own exclusion list with unmounting, `webview_zygote`, `FORCE_DENYLIST_UNMOUNT`, linker and Zygote memory cleanup) stays on. SUSFS 2.x does not even unmount: such an app neither lists these mounts nor reaches them, while root still sees them in `/proc/<pid>/mountinfo`. Count them as the app, not as root.

The daemon decides once per boot and writes `kernel_hiding.status`; the WebUI shows **Hiding: Kernel · SUSFS v…** or **KriZygisk**. The key in `config.prop`:

| `kernel_hiding=` | Behaviour |
|:---|:---|
| `auto` (default) | hand over to the kernel on KernelSU when `ksu_susfs` / `susfs` in `/data/adb/ksu/bin` reports a version; the injector then detaches the OEM-rooted binds the kernel's path list misses, per DenyList app |
| `on` | hand over on any KernelSU kernel (same OEM-path supplement) |
| `off` | KriZygisk unmounts itself and turns `kernel_umount` off (strips module binds from Zygote for every app — breaks modules that modify stock apps) |

APatch and Magisk always keep KriZygisk's own unmounting. The setting applies after a reboot.

KriZygisk does not set SUSFS up: it only asks the SUSFS tool for its version. In the KRILIKD stack the SUSFS rules (mounts, paths, maps, `uname`) belong to [KriSUSFS](https://github.com/krilikd-factory/KriSUSFS), the module that drives the SUSFS built into the kernel.

### 🕶 The DenyList explained

The DenyList hides systemless root's overlays by controlling each app's mount namespace.

| App state | Sees | Typical use |
|:---|:---|:---|
| **Granted root** | root + module mounts | apps that need root |
| **On the DenyList** | a clean namespace | apps that detect root |

KriZygisk unmounts root traces from **Zygote itself**, after a safety check that aborts if a module provides critical resources such as an overlay in `/product`. Otherwise it **switches** the forked app into a cached clean namespace with `setns`. In apps meant to be clean, the app's namespace is made slave and module mounts made after boot are detached (KernelSU, APatch and Magisk).

- **APatch / KernelSU:** enable **Umount modules** for the app.
- **Magisk:** use **Configure DenyList**.

> [!IMPORTANT]
> Keep Magisk's **Enforce DenyList** off. It is Magisk's own mechanism, separate from KriZygisk, and may conflict with it.

## 🪪 Its own names

Every program, log tag and thread has KriZygisk's own name, so a log or a process list never mixes it up with another Zygisk:

| What | Name |
|:---|:---|
| Daemon | `bin/kzd64` / `kzd32` |
| Monitor | `bin/kzmon64` / `kzmon32` |
| Daemon log tag | `kzd64` |
| Injector and monitor log tag | `kzcore64` |
| Daemon thread names | `kzd-worker`, `kzd-crash-guard`, `kzd-cfgwatch` |

The module id and directory are KriZygisk's own too: `krizygisk`. The installer and the diagnostics look for the names of other Zygisk implementations only to find a second one next to KriZygisk.

## 🚪 KRILIKD exec gate

On a KRILIKD kernel built with the opt-in **exec gate** (`CONFIG_KRILIKD_EXEC_GATE`), the kernel holds Zygote for a moment right after `execve()` and tells the monitor, which attaches to it directly. init is not traced.

- Used automatically when `/dev/krilikd_exec_gate` exists; `exec_gate=off` in config.prop keeps init tracing.
- Fail-safe: a held task continues after 3 s on its own, and on any failure (including the kernel's own safe mode) the monitor falls back to tracing init. The status says why (`monitor_gate_fallback`).
- **Stock GKI kernel** (android13-5.15 to android16-6.12): the same gate as a kernel module that you copy yourself to `/data/adb/krizygisk/exec_gate/`; it is never in this ZIP and never downloaded. After a boot that loaded it and did not complete, it is not loaded again until you delete `exec_gate/blocked`. Not yet tested on a phone; see [EXEC_GATE_LKM.md](https://github.com/krilikd-factory/KRILIKD-KERNEL/blob/main/docs/EXEC_GATE_LKM.md) of KRILIKD Kernel.
- The Action button shows `exec_gate` or `ptrace_init` in its *Zygote caught by* row. Every other kernel keeps working as before.

## 🪝 PLT hooks for ZN modules

ZN modules hook imports through `pltHook`. YukiPLT is the default engine; ByteHook and LSPlt stay selectable in the WebUI. Each loaded image gets its own hook chain (two libraries in one APK, unload and reload), the original is valid before it is published, and an image that cannot be matched is refused instead of left queued. `loader/test/zn_hook_host` builds the real `zn_hook.cpp` with the real LSPlt and YukiPLT, plain and under ASan/UBSan; these are host tests, not a phone run. LSPlt's own two-`mremap` window during a first patch is a known upstream limit; YukiPLT has no such window.

## 🧪 Safe resetprop for OnePlus

A small fixed profile, separate from the editable `spoof.prop` list ([Opt-in](#-opt-in-off-by-default)), run automatically on a supported OnePlus:

| Key | Value | Written only if |
|:---|:---:|:---|
| `ro.debuggable` | `0` | it exists and differs |
| `ro.secure` | `1` | it exists and differs |
| `ro.adb.secure` | `1` | it exists and differs |
| `ro.force.debuggable` | `0` | it exists and differs |

- ✅ Once per boot after the boot completes, never in KriZygisk's safe mode, only when two read-only properties agree the device is a OnePlus; it never creates a property or rewrites a correct one. It never touches `ro.boot.*`, vbmeta, verified-boot, warranty, OEM-unlock, build identity or `persist.*`.
- ❌ It is **not** a way to hide root, Zygisk or an unlocked bootloader, or to pass attestation, banking or anti-cheat checks.

## 🤝 ASB + KriZygisk

KriZygisk is the Zygisk provider that [AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost) recognises by name:

- **Recognised exactly.** ASB's provider registry knows KriZygisk by its id and name, so its Zygisk libraries are unparked for it without guessing.
- **Real runtime state.** ASB's device page and `asbdiag` read KriZygisk's documented status files and `events.log`, and show running / partial / not running, the config watcher and safe resetprop. A file from a previous boot is reported as stale, not as current.
- **Quiet launches.** Per-process hook and ZN-plan logs are debug-only in release builds; warnings and errors are kept. ASB's Zygisk part sleeps through `zygisk/dormant` while none of its Zygisk features is on.

**KRINTEGRITY runs on it too.** The Play Integrity part of [KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY) (PlayIntegrityFork) is a Zygisk module, so it needs a Zygisk provider; in the KRILIKD stack that provider is KriZygisk. KriZygisk only loads it, like any other Magisk Zygisk API module, and does not pass Play Integrity itself (see [Hiding](#-hiding)).

<details>
<summary><b>Status contract 1 (for tools)</b></summary>

Read-only, fixed codes only, in the work directory `/data/system_de/kzd/`. Every `*.status` file starts with `schema=1` unless noted; each is written atomically by the component that owns it:

| File | Writer | Fields |
|:---|:---|:---|
| `module.prop` | monitor | `name=KriZygisk`, `monitor_status`, `monitor_stop_reason`, `zygote_<abi>_status`, `daemon_<abi>_status`, `daemon_<abi>_error`, `monitor_zygote_injected_ms`, `monitor_system_server_ms`; `monitor_gate_fallback` (`open`, `protocol`, `refused`, `no_node`) when the exec gate exists or is announced in `/sys/kernel/krilikd/caps` but init is traced instead; `zygote_32_status=unsupported` when a 32-bit Zygote runs next to the 64-bit one (its apps run without modules) |
| `boot_guard.status` | boot guard | `state` (`armed` / `safe` / `rival`), `failed_boots`, `limit`, `rival` |
| `boot_timeline.status` | boot scripts | `PHASE=SECONDS` lines (seconds since the kernel started), no `schema` |
| `exec_gate_lkm` | boot guard | one line, no `schema`, only with `/data/adb/krizygisk/exec_gate`: `loaded <kmi>`, `builtin`, `off`, `blocked`, `unknown_kmi`, `missing <kmi>`, `failed <kmi>: <insmod error>`, `no_device <kmi>` |
| `kernel_hiding.status` | daemon | `mode`, `susfs`, `susfs_version`, `unmount_owner` (`kernel` / `krizygisk`) |
| `crash_protection.status` | daemon | `enabled`, `boot_id`, `suspended=` (one line per module) |
| `modules.status` | daemon | `reporter`, `module=<name>\|<result>` (one line per module), `mem.<id>` (memory estimate), `dormant.<id>=1` (sleeping at its own request) |
| `watcher.status` | daemon | `watcher_mode`, `watcher_watch_state`, `app_list_watch`, `magisk_db_watch` (Magisk) or `root_policy_watch` (KernelSU, APatch), `last_result`, `last_error`, counters (among them `wakeups`, `ignored`) |
| `safe-resetprop.status` | safe resetprop | `state`, `applied`, `already_ok`, `skipped_absent`, `errors` |
| `launch.status` | daemon | time per app start before specialization, in µs, over the last `window` (≤ 64) sampled starts (one in sixteen): `samples`, `window`, `median_us`, `p90_us`, `max_us`, `ipc_total`, `status_writes`, `skipped_samples` (sampled starts that skipped the daemon), `skip_publish_total`; written for the first 4 samples, then once per 4 |
| `monitor_mode` | monitor | one line, no `schema`: `exec_gate`, `ptrace_init`, `ptrace_init_detached`, `ptrace_init_after_gate_safemode` |
| `scope.prop`, `scope.auto` | WebUI, diagnostics | per-app choice of each module; holds set by the integrity check and trial run |
| `events.log` | daemon, diagnostics | `<unix seconds> <text>` lines, capped at 32 KB |

Rules for readers: a missing file means that component did not run (not an error); unknown keys are ignored; a file older than this boot is stale, except one dated before 2001 (mtime below 1000000000): it was written before the clock was set, its age is unknown. A new key is added without changing `schema`; removing a key or changing its meaning raises it. `diagnostics.sh json` prints the status files as one JSON document on request (`status.json`, kept in the work directory); nothing updates it in the background.

</details>

Recommended on OnePlus: KRILIKD Kernel with **SukiSU Nova** or **KernelSU Next** + KriZygisk + ASB. APatch, Magisk and other KernelSU builds remain supported.

## 🛠 Building

Requires JDK 21, Android SDK 37 with NDK `27.2.12479018` and CMake 4.1.2.

```sh
./gradlew zipRelease zipDebug                  # -> module/build/outputs/release/KriZygisk-*.zip (+ .sha256)
loader/test/zygiskd_host/run.sh               # daemon contract + end-to-end protocol (host, plain + ASan/UBSan)
sh module/test/safe-resetprop/run.sh           # safe resetprop with a mock resetprop
node module/test/webui/run.js                  # WebUI in Chromium (Playwright)
loader/test/zn_hook_host/run.sh                # ZN pltHook with real LSPlt + YukiPLT (host, plain + ASan/UBSan)
```

## 💬 Support

| | Where to go |
|:---|:---|
| ❓ **Question** | Mention [@KRILIKD_AI](https://t.me/KRILIKD_AI) in the [KRILIKD FACTORY group](https://t.me/KRILIKD) or write to it in a private chat. |
| 🐞 **Bug** | Collect the log in the ASB WebUI (**Logs → Send logs**), or attach it in the bot's private chat or the [Bugs topic](https://t.me/KRILIKD/3); the bot answers with a log number. Then describe the bug in the GitHub Issues of the right project ([KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/issues/new/choose) · [KriSUSFS](https://github.com/krilikd-factory/KriSUSFS/issues/new/choose) · [KriZygisk](https://github.com/krilikd-factory/KriZygisk/issues/new/choose) · [KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY/issues/new/choose) · [ASB](https://github.com/krilikd-factory/AutoSystemBoost/issues/new/choose)) and give that number. Never attach logs to a public issue. |
| 💡 **Idea** | The [Offers topic](https://t.me/KRILIKD/51) of the group. |
| 🔒 **Vulnerability** | Privately: **Report a vulnerability** on the Security tab of the affected repository ([KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/security) · [KriSUSFS](https://github.com/krilikd-factory/KriSUSFS/security) · [KriZygisk](https://github.com/krilikd-factory/KriZygisk/security) · [KRINTEGRITY](https://github.com/krilikd-factory/KRINTEGRITY/security) · [ASB](https://github.com/krilikd-factory/AutoSystemBoost/security)), as [SECURITY.md](.github/SECURITY.md) says. Never in public. |

What a log contains, who can read it and how to delete it sooner: [log privacy](https://github.com/krilikd-factory/AutoSystemBoost/blob/main/docs/LOG_PRIVACY.md). The bot answers members of the group.

## ⭐ Support the project

KriZygisk is built and tested in my free time. If it is useful to you, you can support its development:

<p align="center">
  <a href="https://paypal.me/lugaru46"><img src="https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="PayPal"></a>
  <a href="https://revolut.me/dmytroa6f7"><img src="https://img.shields.io/badge/Revolut-Support-191C1F?style=for-the-badge&logo=revolut&logoColor=white" alt="Revolut"></a>
</p>

<details>
<summary><b>🪙 Crypto</b> — BTC · ETH · USDT · USDC · SOL · GRAM</summary>

| Asset | Network | Address |
|:--|:--|:--|
| <img src="https://img.shields.io/badge/BTC-F7931A?style=flat-square&logo=bitcoin&logoColor=white" alt="BTC"> | Bitcoin | `3FFogzCGvtJJN4dpxE9QVh1LXJmfFW76ij` |
| <img src="https://img.shields.io/badge/ETH-627EEA?style=flat-square&logo=ethereum&logoColor=white" alt="ETH"> | Ethereum | `0x7ecB66B9F29919D05f602Ba849AB7fAacbe8787e` |
| <img src="https://img.shields.io/badge/USDT-26A17B?style=flat-square&logo=tether&logoColor=white" alt="USDT"> | TRON · TRC-20 | `TWfAxWvU5MRjm87Qsy8uXep7Z3AFAiATuo` |
| <img src="https://img.shields.io/badge/USDC-2775CA?style=flat-square&logo=circle&logoColor=white" alt="USDC"> | Solana | `Epvu3PZR3AVqKYpJeHzQm1WUnn22uM2bEkgmqePMX6tN` |
| <img src="https://img.shields.io/badge/SOL-9945FF?style=flat-square&logo=solana&logoColor=white" alt="SOL"> | Solana | `Epvu3PZR3AVqKYpJeHzQm1WUnn22uM2bEkgmqePMX6tN` |
| <img src="https://img.shields.io/badge/GRAM-0098EA?style=flat-square&logo=ton&logoColor=white" alt="GRAM"> | TON | `UQBj9WmZLqZA7kVU3prBM9gxrbr8d569RrrFD7qLe6FblONc` |

<sub>Send only the listed asset on the listed network — a transfer on another network will not arrive.</sub>
</details>

## 🙏 Credits

- [NeoZygisk](https://github.com/JingMatrix/NeoZygisk) by JingMatrix and [NyaZygisk](https://github.com/HSSkyBoy/NyaZygisk) by NkBe — the code KriZygisk builds on (Zygisk core, Zygisk Next API, trace cleanup).
- [Magisk](https://github.com/topjohnwu/Magisk) and [Zygisk Next](https://github.com/Dr-TSNG/ZygiskNext) — Zygisk and the ZN API.
- [ZNNext](https://github.com/VeryBaaad/ZNNext), [Dobby](https://github.com/LSPosed/Dobby), [rv64hook](https://github.com/eirv/riscv64-inline-hook), [YukiPLT](https://github.com/Rouyashiki/YukiPLT), [LSPlt](https://github.com/LSPosed/LSPlt), [xz-embedded](https://github.com/tukaani-project/xz-embedded).

KriZygisk is developed by [krilikd](https://github.com/krilikd). It grew from NyaZygisk, itself a fork of NeoZygisk; every original copyright notice is kept and their original commits, with every author, are on the branch [`history-2026-12-15`](https://github.com/krilikd-factory/KriZygisk/tree/history-2026-12-15), see [NOTICE](NOTICE). KriZygisk is not an upstream release and is not endorsed by the upstream authors. The base, upstream links and every intentional difference are in [UPSTREAM.md](UPSTREAM.md).

## ⚖️ License

[GNU General Public License v3.0](LICENSE), like NeoZygisk and NyaZygisk. The rules for the project's names and logos are in [NOTICE](NOTICE).
