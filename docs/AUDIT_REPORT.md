# Технический аудит SKSE-плагина ExteriorSoundBridge

**Дата аудита:** 2026-12-24  
**Версия проекта:** `0.4.2` ([CMakeLists.txt](file:///D:/SKSE_dev/ExteriorSoundBridge/CMakeLists.txt))  
**Целевые среды:** Skyrim SE `1.5.97` / Skyrim AE `1.6.1170` (`CommonLibSSE-NG-alandtse`, C++23)  
**Проверено в рамках аудита:**
- Все 14 заголовочных файлов в `include/` и все 14 исходных файлов в `src/`.
- Система сборки и развёртывания: [CMakeLists.txt](file:///D:/SKSE_dev/ExteriorSoundBridge/CMakeLists.txt), [build.bat](file:///D:/SKSE_dev/ExteriorSoundBridge/build.bat), `cmake/*`, [ExteriorSoundBridge.ini](file:///D:/SKSE_dev/ExteriorSoundBridge/config/ExteriorSoundBridge.ini), [meta.ini](file:///D:/SKSE_dev/ExteriorSoundBridge/config/meta.ini).
- Документация проекта: [README.md](file:///D:/SKSE_dev/ExteriorSoundBridge/README.md), [README.ru.md](file:///D:/SKSE_dev/ExteriorSoundBridge/README.ru.md), [ARCHITECTURE.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/ARCHITECTURE.md), [CHANGELOG.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/CHANGELOG.md), [Discription.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/Discription.md), [skyrim-audio.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/skill/skyrim-audio.md), [street-loader.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/skill/street-loader.md).
- Точные смещения и размеры структур движка в [CommonLibSSE-NG-alandtse](file:///D:/SKSE_dev/donors/CommonLibSSE-NG-alandtse/include/RE) (`BSGameSound`, `BSXAudio2GameSound`, `X3DAUDIO_EMITTER`, `ShadowSceneNode`, `bhkWorld`, `bhkNiCollisionObject`, `TESObjectCELL`, `BSSpinLock`).
- Живые логи игры (AE `1.6.1170`, Вайтран, `2026-12-24`): [ExteriorSoundBridge.log](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log) (621 строка, v0.4.1) и [ExteriorSoundBridge.prev.log](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.prev.log) (1292 строки, v0.4.0), а также развёрнутые INI в MO2.

> [!NOTE]
> Аудит выполнен строго в режиме анализа: исходный C++-код, конфиги и скрипты сборки **не изменялись**.

---

## Краткое резюме

Кодовая база написана чисто, модульно и с хорошей инженерной дисциплиной (предварительная валидация всех точек перехвата до установки первого хука, аккуратное разделение ответственности, низкая цена кадра в игре: `~0.45 мс` update + `~0.48 мс` physics в Вайтране). Тем не менее глубокая проверка выявила **23 дефекта** разной критичности, включая **5 критических** (Use-After-Free в звуковом потоке, поломка и затирание `sMuffleCurve`, висячие указатели после выхода в главное меню, потенциальный NULL-CTD и утечка `ShadowSceneNode` по ~3.4 МБ) и **7 высоких** (отсутствие глухости на начальном транзиенте каждого звука, сброс `fReverb*` из основного INI, застревание NPC в `KeepOnGround` с 2782 срабатываниями в живом логе, нерабочая погода в интерьерах со `sky mode 2`, декоративный `fTalkDistance` и др.).

### Сводная таблица находок

| ID | Уровень | Модуль | Суть проблемы |
|---|---|---|---|
| **C1** | Критический | `SoundTap` | Use-After-Free кривых X3DAudio в `Pause()` при гонке с аудиопотоком + невыровненные `float` (`pack(1)`) в `Muffle` |
| **C2** | Критический | `Settings` | Двойной баг `sMuffleCurve`: `Points()` ломается на пробелах из примера в INI, а `SaveSound()` стирает `sMuffleCurve` из `user.ini` |
| **C3** | Критический | `Street` / `Director` / `main` | `ResetGameHook` не сбрасывает `Director`/`Weather`, нет обработчика `kNewGame` -> висячие указатели `way` при выходе в главное меню |
| **C4** | Критический | `Cells` / `Street` | Разыменование `loadedData` без null-проверки в `AnimateReferences()` + нереентерабельность `LargeRefCellHook` |
| **C5** | Критический | `LightScene` | Бесконечная утечка `ShadowSceneNode` (~3.4 МБ) в `holding` + слепая перезапись `shadowSceneNode[3]` |
| **H1** | Высокий | `SoundTap` | `Hold()` оставляет `direct=1.0`, `reverb=1.0` -> первые 16–66 мс каждого звука (весь транзиент шага) звучат без глухости и со 100% эхом; `pLPFReverbCurve` не глушится |
| **H2** | Высокий | `Settings` | `ReadSound(user)` безусловно перетирает `fReverbSteps/Speech/Work/Ambience` из основного INI обратно значением `fReverb` |
| **H3** | Высокий | `Street` | `KeepOnGround()` навсегда запирает NPC на месте (2782 раза в живом логе -> спам шагов); `GroundUnderStreet()` возвращает `true` при `probed == 0`; `RestoreStilled()` не проверяет `rigid->world == havok` |
| **H4** | Высокий | `Weather` | `Weather::Update()` отключается в интерьерах с `sky mode 2` (0 срабатываний из 30 отчётов в живых логах); data race в `BuildUnjudged()` при мутации `standard->conditions` |
| **H5** | Высокий | `Speech` | Настройка `fTalkDistance` влияет только на счётчик `inReach` в логе, но не меняет реальную дистанцию разговоров в игре |
| **H6** | Высокий | `Director` / `SoundTap` | Рассинхрон `BeforeTrip()` и `Leave()` (ложные `REPORT off` и битые дистанции) + неочищаемый `movedImpacts` при переключении дверей (<1 с) + torn read `listenerX/Y/Z` |
| **H7** | Высокий | `Director` | `AmbienceCategories()` без `po3_Tweaks` находит `0` категорий, уводя огонь/воду в `Kind::kWork` |
| **M1** | Средний | `Text` / `Director` / `Menu` | `Text::Use()` отклоняет `sLanguage=ru` (`size >= 3`); смена языка не обновляет `status.mode` и подписи пунктов меню |
| **M2** | Средний | `Menu` / `Settings` | `ResetSound()` делает синхронный Win32 I/O (~15 обращений к INI) в потоке рендера DX11 и не сбрасывает `muffleFall` |
| **M3** | Средний | `SoundTap` / `Director` | `wall -` у 26% уличных звуков в логе (`111/428`) из-за забора после `DestroyHook`; инвертированные метки `STREET`/`interior` в режиме `Room`; `DescriptorOf()` не видит `BGSCompoundSoundDef` |
| **M4** | Средний | `Director` / `Room` | `FindExit()` не переключает выход в больших интерьерах и не фильтрует `IsMarker()`; частые переприкрепления комнат в городе; одиночный `Room::refused`; `DropStrayLights()` не пропускает `kAttaching` |
| **M5** | Средний | `Room` | `TryLock()` зовёт `Clock::now()` на каждой итерации спинлока; непроверенный `static_cast<TESObjectCELL*>` в `SearchDoorsHook` |
| **M6** | Средний | `SoundTap` / `Speech` / `Cells` | `InstallEarly()` не поддерживает chaining при наличии сторонних `E9`-хуков; `Speech::Install()` без 4-вариантного `Hooks::Offset`; неатомарные `Cells::attaching/detaching` |
| **M7** | Средний | `Settings` / `Director` / `main` | Буфер `MAX_PATH` в `Settings::File()`; нет null-проверки `ProcessLists` в `OwnerOf()`; `flush_on(info)` на каждую строку звука |
| **L1** | Низкий | `CMake` / `docs` | Дрейф версий (`0.2.0`/`0.4.0`/`0.4.2`), опечатка `Discription.md`, противоречие комментариев/README с `copy_if_different` для INI |
| **L2** | Низкий | `SoundTap` | Нет `static_assert(offsetof(...))` для сырых смещений `BSXAudio2GameSound`; константа `48000.0f` без учёта `44.1 кГц`; эвристика `Valid()` вместо флага `PositionSet` |
| **L3** | Низкий | `Director` / `Settings` | Неиспользуемая переменная `inside`, остающийся `.tmp` при ошибке `MoveFileExW`, дублированный FormID в логе `street: door ... leads into` |
| **L4** | Низкий | Проект | Отсутствие unit-тестов для чистой логики (`Points`, `MufflePart`, `DoorMapping`, `Footprint`, `Weather::Amount`) |

---

## Что проверено и реализовано качественно

- **Смещения структур сверены с `CommonLibSSE-NG-alandtse` — все текущие значения верны:**
  - `RE::ShadowSceneNode`: размер `0x308` для SE и AE (`VR` отключён в CMake).
  - `RE::bhkWorld::toggleCollision`: `+0xC5F9` (подтверждено `static_assert` в [Street.cpp:635](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L635)).
  - `RE::BSGameSound`: `resourceID` `+0x40`, `soundType` `+0x50`, `durationMilliseconds` `+0x60`, `volume` `+0x70`, `category` `+0xB0`, `outputModel` `+0xB8`.
  - `RE::BSXAudio2GameSound`: `sourceVoice` `+0x128`, `emitter` `+0x168` (`pLPFDirectCurve` `+0x1C8`, `pReverbCurve` `+0x1D8`).
  - `RE::bhkNiCollisionObject::flags`: `REX::EnumSet<Flag, uint32_t>` (4 байта).
- **Безопасность перехватов:** все сайты проверяются целиком до установки первого хука (`ok &= ...`), при несовпадении загрузчик отключается без падения игры; в `Hooks::RedirectCall`/`RedirectVfunc` оригинал сохраняется *до* записи хука; прологи для `AtEntry` (`4C 8B DC 57 41 54`, `48 8B C4 56 57`, `48 89 5C 24 08`, `40 53 48 83 EC 30`) позиционно независимы; стек в `UnloadHook` (`push` x4 + `sub rsp, 28h`) корректно выровнен на 16 байт; бюджета трамплина `1024` байта с запасом хватает (~365 байт на все хуки).
- **Производительность по живым логам:** `update 0.42–0.48 мс`, `physics 0.43–0.49 мс` в Вайтране (`Street`), `update 0.18–0.23 мс`, `physics 0.33–0.82 мс` (`Room`); утечек или зависаний очередей `stuck in the queue` не зафиксировано (`0 reference(s) stuck in the queue`).

---

## Критические проблемы (Critical)

### C1. Use-After-Free кривых X3DAudio в `SoundTap::Pause()` и невыровненные `float` в `struct Muffle`

**Места в коде:** [SoundTap.cpp:212-243](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L212-L243), [SoundTap.cpp:526-543](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L526-L543), [SoundTap.cpp:563-575](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L563-L575).

**Суть проблемы (два связанных дефекта):**
1. **Use-After-Free между главным потоком и звуковым потоком (`BSAudioManagerThread`):**
   При любом переходе через дверь, смене комнаты, загрузке сейва или выходе в меню главный поток вызывает `SoundTap::Pause()`:
   ```cpp
   std::unique_lock guard(muffledLock);
   for (const auto& [sound, state] : muffled) {
       Clear(sound); // обнуляет emitter.pLPFDirectCurve и pReverbCurve
   }
   muffled.clear();  // немедленно вызывает delete для всех Muffle!
   ```
   Звуковой поток, выполняющий `BSXAudio2GameSound::UpdateEmitterPosition()` (vfunc `0x0D`) -> `X3DAudioCalculate()`, **не захватывает `muffledLock`**. Если `X3DAudioCalculate` уже прочитал указатель `pLPFDirectCurve`/`pReverbCurve` в регистр за наносекунды до `Clear(sound)`, последующий `muffled.clear()` освобождает память `Muffle` прямо под работающим `X3DAudioCalculate` -> **UAF / Access Violation CTD** или чтение мусора/NaN в DSP-фильтр.
2. **Невыровненная запись `float` через границу кэш-линии (`#pragma pack(push, 1)`):**
   Структура `CurvePoint` объявлена внутри `#pragma pack(push, 1)` ([SoundTap.cpp:212-221](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L212-L221)), поэтому `alignof(CurvePoint) == 1`. В `struct Muffle` ([SoundTap.cpp:233-243](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L233-L243)) перед `CurvePoint direct[2]` стоит `bool impact` (1 байт), сдвигая `direct[0].value` на смещение `+5` байт (не выровнено по 4 байтам и может пересекать 64-байтную границу кэш-линии). Запись `state->direct[i].value` из главного потока в `UpdateTone()` при параллельном чтении из `X3DAudioCalculate` на звуковом потоке — неатомарный data race (риск torn float / NaN, UB по C++23).

**Варианты решения (унифицированный рекомендуется):**
- **Вариант 1 (унифицированный, рекомендуемый):** Перехватить `BSXAudio2GameSound::UpdateEmitterPosition` (vfunc `0x0D`), который всегда исполняется в том же звуковом потоке, что и `SetPosition`/`Play`/`Destroy`:
  - В `Pause()` выставлять только атомарный флаг/поколение (`generation`) и *не* удалять `Muffle` с главного потока.
  - Внутри хука vfunc `0x0D` на звуковом потоке: если звук устарел (`generation` сменился) — обнулить `pLPFDirectCurve`/`pReverbCurve` и удалить запись из `muffled` **до** вызова оригинального `UpdateEmitterPosition`; иначе — пересчитать `direct`/`reverb` прямо здесь перед `X3DAudioCalculate`.
  - Это **одним решением устраняет сразу 4 проблемы**: UAF в `Pause()`, data race в `UpdateTone()`, несинхронное чтение `BSGameSound::category` с главного потока и баг **H1** (незаглушённый первый транзиент)!
- **Вариант 2 (минимальный, если оставить `UpdateTone` на главном потоке):** Убрать `pack(1)` с `CurvePoint` (два `float` имеют размер 8 байт без padding; `pack(1)` нужен только на `Curve`), разместить `CurvePoint` с `alignas(8)` в начале `Muffle` до `bool impact`, а при `Pause()` переносить освобождаемые `std::unique_ptr<Muffle>` в quarantine-вектор с удалением не ранее чем через 250–500 мс (несколько циклов `0x0D` по 66 мс).

---

### C2. `sMuffleCurve` полностью неработоспособна: баг парсинга пробелов в `Points()` и затирание в `SaveSound()`

**Места в коде:** [Settings.cpp:74-92](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L74-L92), [Settings.cpp:178-195](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L178-L195), [ExteriorSoundBridge.ini:56](file:///D:/SKSE_dev/ExteriorSoundBridge/config/ExteriorSoundBridge.ini#L56).

**Суть проблемы:**
1. **`Settings::Points()` ломается на пробелах из собственного примера в INI и README:**
   В [ExteriorSoundBridge.ini:56](file:///D:/SKSE_dev/ExteriorSoundBridge/config/ExteriorSoundBridge.ini#L56) и [README.md:30](file:///D:/SKSE_dev/ExteriorSoundBridge/README.md#L30) приведён формат:
   `sMuffleCurve=0:1.0, 1500:0.7, 4000:0.45`
   Однако `Points()` передаёт подстроки после `split(',')` напрямую в `std::from_chars` без удаления пробелов. По стандарту C++ `std::from_chars` **не пропускает ведущие пробелы**: токен `" 1500:0.7"` немедленно даёт `std::errc::invalid_argument`, и `Points()` молча возвращает `{}` (в логе — `over 0 point(s)` без предупреждения). Кроме того, не проверяется `endDistance == item.data() + colon` и `endPart == item.data() + item.size()`, поэтому мусор в хвосте токена (`"0abc:1.0xyz"`) не отбрасывается.
2. **`Settings::SaveSound()` стирает `sMuffleCurve` из `ExteriorSoundBridge.user.ini`:**
   В версии `0.4.2` ([CHANGELOG.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/CHANGELOG.md#L5)) чтение `sMuffleCurve` добавили в `ExteriorSoundBridge.user.ini`, чтобы кривая не терялась при обновлении основного INI. Но `SaveSound()` открывает `user.ini.tmp` с `std::ios::trunc` и записывает только числовые ключи `[Sound]`, **полностью пропуская `sMuffleCurve`**. Любое изменение любого ползунка или чекбокса в меню мгновенно удаляет `sMuffleCurve` из `user.ini`.

**Решение:**
- Добавить helper `Trim(std::string_view)` (удаление `' '`/`'\t'`) вокруг `,` и `:` в `Points()`, проверять полное потребление токена (`endDistance == ...` и `endPart == ...`), а при невалидной непустой строке писать `logger::warn(...)`.
- Сохранять исходную (или сериализованную из `muffleFall`) строку `sMuffleCurve` в `Settings` и обязательно записывать её в `SaveSound()`.

---

### C3. Выход в главное меню (`ResetGameHook`) и запуск новой игры (`kNewGame`) оставляют висячие указатели в `Director`

**Места в коде:** [Street.cpp:265-277](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L265-L277), [main.cpp:28-43](file:///D:/SKSE_dev/ExteriorSoundBridge/src/main.cpp#L28-L43), [Director.cpp:440-455](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L440-L455).

**Суть проблемы:**
- `ResetGameHook::Thunk()` ([Street.cpp:269-275](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L269-L275)) вызывает только `Room::Release()` и `Street::LetGoOfWorld()`, **в обход `Director`**.
- После выхода в главное меню в `Director` остаются неочищенными: `way` (с сырыми указателями `TESWorldSpace* world` и `TESObjectCELL* room`), `decided = true`, `currentSpace != 0`, `watched` (подписки `animationSink`), `Weather::loops` (активные хэндлы погоды), `SoundTap::tracked`.
- В [main.cpp:28-43](file:///D:/SKSE_dev/ExteriorSoundBridge/src/main.cpp#L28-L43) обрабатывается только `kPreLoadGame`, но **не `kNewGame`**. При старте новой игры после выхода в главное меню `kPreLoadGame` не приходит, и `Director::Update()` начинает кадр со старым состоянием от прошлой игровой сессии.

**Решение:**
- Экспортировать в `Director` единую функцию `OnResetGame()` (вызывающую `Leave(...)` без финального `CollectSounds`/`Report`, плюс `Street::LetGoOfWorld(...)`, сброс `currentSpace = 0`), вызывать её из `ResetGameHook::Thunk()`, `kPreLoadGame` и `kNewGame`.

---

### C4. Null-разыменование `loadedData` в `Cells::AnimateReferences()` и нереентерабельность `LargeRefCellHook`

**Места в коде:** [Cells.cpp:68-78](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Cells.cpp#L68-L78), [Street.cpp:113-126](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L113-L126), [Street.cpp:307](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L307).

**Суть проблемы:**
1. В `Cells::AnimateReferences()` ([Cells.cpp:72](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Cells.cpp#L72)) выполняется `a_cell->GetRuntimeData().loadedData->unk040` без проверки `loadedData != nullptr` (при том, что `Cell3D()` и `Queued()` в том же файле эту проверку делают). При выгрузке/частичной инициализации ячейки — немедленный CTD.
2. В `LargeRefCellHook::Thunk()` ([Street.cpp:117-123](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L117-L123)) `cell = nullptr` сбрасывает `thread_local` без сохранения предыдущего значения, а `LargeRefCellHook::WorldSpace()` ([Street.cpp:124](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L124)) разыменовывает `cell` без проверки на `nullptr`. При вложенном вызове `17811/18223` на том же потоке внешний вызов получит `cell == nullptr` -> CTD.
3. На [Street.cpp:307](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L307) используется голый `write_call<5>` (без `RedirectCall`), что обрывает цепочку чужого хука, хотя [Street.cpp:291](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L291) `Hooks::IsCall` допускает chaining.

**Решение:**
- В `AnimateReferences()` проверять `auto* loaded = a_cell ? a_cell->GetRuntimeData().loadedData : nullptr; if (!loaded) return;`.
- В `LargeRefCellHook` сохранять и восстанавливать `const auto prev = std::exchange(cell, a_cell);` (RAII) и в `WorldSpace(RE::TES* a_tes)` использовать `cell ? cell->GetRuntimeData().worldSpace : originalWorldSpace(a_tes)` через `Hooks::RedirectCall`.

---

### C5. Бесконечная утечка `ShadowSceneNode` (~3.4 МБ каждая) в `LightScene::holding` и перезапись `shadowSceneNode[3]`

**Места в коде:** [LightScene.cpp:10-14](file:///D:/SKSE_dev/ExteriorSoundBridge/src/LightScene.cpp#L10-L14), [LightScene.cpp:108-130](file:///D:/SKSE_dev/ExteriorSoundBridge/src/LightScene.cpp#L108-L130).

**Суть проблемы:**
1. В `LightScene::Retire()` ([LightScene.cpp:129](file:///D:/SKSE_dev/ExteriorSoundBridge/src/LightScene.cpp#L129)):
   ```cpp
   (empty ? retired : holding).push_back(std::move(a_scene));
   ```
   Любая сцена, освобождённая с непустым списком детей (например, при перехвате ячейки движком или оставшемся persistent-узле), навсегда оседает в `holding` (~3.4 МБ памяти на каждую такую сцену), без логирования, без повторной попытки очистки и без освобождения даже при `LetGoOfWorld()`.
2. `LightScene::Create()` ([LightScene.cpp:110-112](file:///D:/SKSE_dev/ExteriorSoundBridge/src/LightScene.cpp#L110-L112)) всегда регистрирует `idle` в фиксированный слот `kSlot = 3`, не проверяя, свободен ли `BSShaderManager::State::GetSingleton().shadowSceneNode[3]`. При наличии другого мода, занявшего слот 3, его сцена будет молча перезаписана.

**Решение:**
- Перед регистрацией проверять свободный слот среди `{3, 2}` (если оба заняты — логировать ошибку и не перезаписывать чужую сцену).
- При `Retire()` явно откреплять оставшиеся дочерние узлы или периодически проверять `holding` (переводить опустевшие сцены в `retired`), логировать `logger::warn` при попадании сцены в `holding` и очищать `holding` на `ResetGameHook`.

---

## Проблемы высокого приоритета (High)

### H1. Незаглушённый начальный транзиент (`0–66 мс`) у каждого нового звука + яркая реверберация (`pLPFReverbCurve`)

**Места в коде:** [SoundTap.cpp:233-272](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L233-L272), [SoundTap.cpp:372-378](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L372-L378).

**Суть проблемы:**
- `Hold()` создаёт `Muffle` с дефолтными точками `direct = {1.0f, 1.0f}` (8000 Гц — без глухости) и `reverb = {1.0f, 1.0f}` (100% эхо комнаты), присваивает их `BSXAudio2GameSound` и сразу передаёт управление `func(a_sound, place)`.
- Первый расчёт `X3DAudioCalculate` и `SetOutputFilterParameters` происходит **немедленно внутри `SetPosition`** — до того, как главный поток вызовет `UpdateTone()` и аудиопоток дойдёт до следующего 66-мс тика `UpdateEmitterPosition()`.
- В результате начальная атака (транзиент) каждого шага, удара, двери или реплики первые `16–66 мс` звучит **без фильтра глухости и со 100% эхом комнаты**.
- Дополнительно: поле `emitter.pLPFReverbCurve` (`+0x1D0`) не задаётся (`nullptr` -> дефолт X3DAudio `0.75` ≈ `6000 Гц`), поэтому отражённый хвост реверберации звучит значительно ярче прямого сигнала, срезанного на `900 Гц`.

**Решение:**
- Вычислять `direct` и `reverb` сразу при создании/обновлении в `Hold()` (или унифицированно в хуке vfunc `0x0D` из **C1**), используя кэшированные `listenerX/Y/Z` и `Settings::MufflePart()`.
- Опционально задавать `pLPFReverbCurve` (`+0x1D0`) на ту же кривую `directCurve`, чтобы эхо комнаты тоже не имело неестественно ярких ВЧ.

---

### H2. `Settings::ReadSound()` перетирает раздельные `fReverb*` из основного INI обратно значением `fReverb`

**Места в коде:** [Settings.cpp:108-115](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L108-L115), [Settings.cpp:142-143](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L142-L143).

**Суть проблемы:**
`Settings::Load()` вызывает `ReadSound(main)`, а затем `ReadSound(user)`. Внутри `ReadSound()` строка 110:
```cpp
read(L"fReverb", reverb, 0.0f, 1.0f);
reverbSteps = reverbSpeech = reverbWork = reverbAmbience = reverb.load();
read(L"fReverbSteps", reverbSteps, 0.0f, 1.0f);
...
```
Даже если `ExteriorSoundBridge.user.ini` **вообще не существует**, вызов `ReadSound(user)` на строке 110 безусловно перезаписывает уже прочитанные из `ExteriorSoundBridge.ini` значения `fReverbSteps`, `fReverbSpeech`, `fReverbWork`, `fReverbAmbience` общим значением `reverb`. Пользователи без SKSE Menu Framework (или до первого сохранения через меню) фактически лишены возможности задать раздельное эхо в основном INI.

**Решение:**
- Выполнять `ReadSound(user)` только если файл существует (`std::filesystem::exists(user, error)`), и перезаписывать `reverbSteps/Speech/Work/Ambience` значением `fReverb` **только если сам ключ `fReverb` реально присутствовал в данном файле** (а не вернул fallback-значение по умолчанию).

---

### H3. Застревание NPC в `Street::KeepOnGround()` (2782 удержания в живом логе), пустая проверка `GroundUnderStreet()` и небезопасный `deactivate()`

**Места в коде:** [Street.cpp:444-534](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L444-L534).  
**Подтверждение в живых логах:** [ExteriorSoundBridge.log:422](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log#L422) (`3 person(s) held up 2782 time(s) for lack of ground`), [L585](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log#L585) и [L607–L621](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log#L607-L621) (стражник `0003707B` бесконечно шагает на одном месте `(24752,-6540,-3263)` и спамит шаги каждые `0.5 с`); [ExteriorSoundBridge.prev.log:297](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.prev.log#L297) (`9 person(s) held up 824 time(s)`).

**Суть проблемы (3 дефекта в физике улицы):**
1. **`KeepOnGround()` (`Street.cpp:508-530`) навсегда фиксирует NPC в точке без земли:**
   - Цикл проверяет всех `highActorHandles` в `havok`-мире без ограничения по прикреплённым ячейкам `cells` (захватывая NPC за границей 3x3).
   - Когда `footing.held` становится `true`, в следующем кадре проверяется `at = footing.place` и делается `actor->SetPosition(footing.place, true)`. Поскольку под `footing.place` земли нет, `GroundBelow()` снова возвращает `false` — актёр попадает в бесконечную петлю: его телепортируют на место каждый кадр, но ИИ продолжает проигрывать анимацию ходьбы и генерировать паразитные шаги.
2. **`GroundUnderStreet()` (`Street.cpp:477-498`) даёт ложный `true` при `probed == 0`:**
   - `cell->ForEachReference` не включает persistent-жителей города; если в 3x3 нет временных инвентарных предметов/акторов (`probed == 0`), выражение `grounded * 4 >= probed * 3` вычисляется как `0 >= 0` (`true`) и включает Havok без единой пробы земли.
3. **`RestoreStilled()` (`Street.cpp:469-473`) не проверяет принадлежность `rigid` миру `havok`:**
   - Вызов `deactivate(rigid)` на теле, которое к моменту `Release()` уже было удалено из `havok` (`rigid->world != havok`), небезопасен для Havok.

**Решение:**
- В `KeepOnGround()` фильтровать актёров по `Holds(cell)` (или `Footprint`), а при `footing.held == true` дополнительно проверять `GroundBelow` в текущей желаемой позиции актёра (или в точке со смещением обратно к центру 3x3), чтобы NPC мог выйти из удержания, развернувшись на твёрдую землю.
- В `GroundUnderStreet()` возвращать `probed > 0 && grounded * 4 >= probed * 3` и при малом числе временных объектов добирать пробы из `persistentActors` (внутри `cells`).
- В `RestoreStilled()` добавлять `rigid` в `woken` только если `rigid->world == havok->GetWorld2()`.

---

### H4. Неработающая погода в интерьерах со `sky mode 2` (0/30 отчётов в логах) и data race в `Weather::BuildUnjudged()`

**Места в коде:** [Weather.cpp:62-78](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Weather.cpp#L62-L78).  
**Подтверждение в живых логах:** В обоих логах (`ExteriorSoundBridge.log` и `.prev.log`) во всех 30 интерьерных отчётах (таверна `0001605E` и дом `000165B6`) зафиксирован `sky mode 2` (`kSkyDomeOnly`), и **ни в одном отчёте** не играла ни одна погодная петля (`reports with weather loops playing: 0`).

**Суть проблемы:**
1. В сборках с модами освещения/погоды (Lux, NAT, ELFX и т.п.) многие интерьеры имеют флаг неба -> `sky->mode == RE::Sky::Mode::kSkyDomeOnly (2)`. Строка [Weather.cpp:75](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Weather.cpp#L75) немедленно останавливает `Weather` при `sky->mode == kSkyDomeOnly`. Однако если аудиомоды ставят на погодные дескрипторы условие `IsInInterior == 0`, то при `kSkyDomeOnly` движок сам отбрасывает погодный звук, а плагин — отказывается его играть, в результате в интерьере тишина.
2. `Weather::BuildUnjudged()` ([Weather.cpp:62-70](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Weather.cpp#L62-L70)) временно зануляет `standard->conditions = nullptr` непосредственно в разделяемой форме `BGSSoundDescriptorForm` без блокировки — это data race, если фоновый/аудиопоток одновременно обращается к условиям того же дескриптора.

**Решение:**
- Проверять реальное наличие активных звуков в `Sky::skySoundList` (уже документированном в [skyrim-audio.md:21](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/skill/skyrim-audio.md#L21)) вместо слепого отключения по `sky->mode == kSkyDomeOnly` — играть петлю, если движок сам её не играет.
- Вместо мутации `standard->conditions` (или хотя бы с минимизацией окна) изучить хук `BGSStandardSoundDef::DoResolve` (`AE 21324`) с `thread_local bool bypassConditions` — полностью исключает гонку на разделяемом `TESForm`.

---

### H5. `fTalkDistance` в INI не влияет на геймплей

**Места в коде:** [Speech.cpp:41-52](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Speech.cpp#L41-L52), [ExteriorSoundBridge.ini:62-63](file:///D:/SKSE_dev/ExteriorSoundBridge/config/ExteriorSoundBridge.ini#L62-L63).

**Суть проблемы:**
Комментарий в INI обещает: `; Nearer than this the player is, two street NPCs may start to talk`. Но `TalkDistanceHook::Thunk` сравнивает `squared` с `Settings::Get().talkDistance` **только** для подсчёта статистики `inReach`, возвращая движку неизменённый `squared`. Движок всё равно сравнивает его со своим GMST `fDistancetoPlayerforConversations` (`3000.0`).

**Решение:**
- Если цель — реально управлять радиусом из INI: при `squared > reach * reach` возвращать `FLT_MAX`, а при `reach != 3000.0f` и `squared <= reach * reach` — масштабировать `squared * (gmst / reach)^2` (либо при `reach <= 0` отключать подмену).

---

### H6. Рассинхрон `BeforeTrip()` / `Director::Leave()`, неочищенный буфер `movedImpacts` и torn-чтение `listenerX/Y/Z`

**Места в коде:** [Street.cpp:219-234](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Street.cpp#L219-L234), [Director.cpp:271-285, 440-455](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L440-L455), [SoundTap.cpp:113-157, 364-370, 546-575](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L113-L157).

**Суть проблемы:**
1. При переходе через дверь `BeforeTrip()` освобождает `Street`/`Room` и вызывает `SoundTap::Pause()` до смены ячейки. После экрана загрузки `Director::Update()` обнаруживает `space != currentSpace` и вызывает `Leave()` -> `CollectSounds()` + `Report()`. В этот момент:
   - `player->GetPosition()` уже в **новом** пространстве, а `heardAt` — в координатах **старого** (искажение расстояний в последних звуках);
   - `Report()` печатает ложные `REPORT street off ... (physics off)` / `REPORT room off` и `sky mode` нового пространства (видно в [ExteriorSoundBridge.log:426-427, 522-523](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log#L426-L427)).
2. Буфер `movedImpacts` ([SoundTap.cpp:139-156](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L139-L156)) не очищается в `Start()`/`Pause()`/`Stop()` и просматривается от индекса `0`, а не от самой свежей записи. При быстром переключении комнат на улице (в [ExteriorSoundBridge.log:450-458](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log#L450-L458) интервал составил `497 мс`, меньше TTL `1 с`) старая запись может совпасть в `MovedFrom()`, `ToHere(from)` не найдёт её в новой комнате, и звук останется в «воротной» точке — прямо в координатах игрока.
3. Тройка `listenerX`, `listenerY`, `listenerZ` читается в `RemapForGate()` тремя независимыми `relaxed`-атомиками: при телепорте возможна смешанная координата `(newX, oldY, oldZ)`.

**Решение:**
- Вызывать `Director::Leave("the player sets off")` прямо из `BeforeTrip()` (до `Street::Release`/`Room::Release`), чтобы финальный отчёт и `CollectSounds()` снимались при валидных координатах и живом состоянии.
- Очищать `movedImpacts` в `Start()`/`Pause()` и искать в обратном порядке (от `movedNext - 1`).
- Хранить позицию слушателя под `mapLock` (который `RemapForGate` и так уже берёт через `shared_lock`!) или через seq-lock — уберёт torn-координаты без лишних блокировок.

---

### H7. Скрытая зависимость `AmbienceCategories()` от `po3_Tweaks`

**Места в коде:** [Director.cpp:139-152](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L139-L152), [Director.cpp:458-470](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L458-L470).

**Суть проблемы:**
`AmbienceCategories()` определяет категории огня и воды по префиксу имени из `NameOf(form)`. Без `po3_Tweaks.dll` движок Skyrim SE/AE не хранит EditorID для `BGSSoundCategory` (`GetFormEditorID()` возвращает `""`), поэтому `NameOf()` возвращает hex FormID, `AmbienceCategories()` собирает `0` категорий, и все звуки огня/воды попадают в `Kind::kWork` (ползунки `Огонь и вода` перестают действовать). В `README.md` требование `po3_Tweaks` не указано.

**Решение:**
- Добавить резервное сопоставление по ванильным FormID (`Skyrim.esm` `AudioCategoryAMB`, `AudioCategoryAMBr`, `AudioCategoryWaterFallsAndRapids` через `TESDataHandler::LookupForm`) на случай отсутствия `po3_Tweaks`, плюс логировать предупреждение, если `found.empty()`.

---

## Проблемы среднего приоритета (Medium)

### M1. `Text::Use()` отклоняет `sLanguage=ru`; смена языка не обновляет `status.mode` и названия вкладок
- [Text.cpp:19](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Text.cpp#L19): условие `a_language.size() >= 3` противоречит [Settings.h:11](file:///D:/SKSE_dev/ExteriorSoundBridge/include/Settings.h#L11) (`// anything beginning with ru is Russian`) и отвергает стандартный код `"ru"`/`"RU"`. Заменить на `>= 2`.
- [Director.cpp:665-668](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L665-L668): `status.mode` записывается готовой переведённой строкой один раз в `Install()` и при смене языка в меню остаётся на старом языке до перезапуска игры. Хранить в `Status` enum-состояние и форматировать через `Text::Now()` непосредственно в `Menu::RenderStatus()`.
- [Menu.cpp:159-160](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Menu.cpp#L159-L160): названия страниц в боковом меню SMF регистрируются один раз на `kPostLoad` и не обновляются при смене языка (стоит отметить в UI-подсказке или использовать нейтральные/перерегистрируемые заголовки).

### M2. Синхронный файловый ввод-вывод в потоке рендера DX11 при нажатии `ResetSound()`
- [Menu.cpp:104-106](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Menu.cpp#L104-L106): кнопка сброса вызывает `settings.ResetSound()` прямо в `RenderSound()` (поток `Present`), выполняя ~15 Win32-чтений `GetPrivateProfile*W` на диске и конкурируя с отложенным `Save()` на главном потоке.
- Кроме того, `ResetSound()` ([Settings.cpp:154-176](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L154-L176)) не сбрасывает `muffleFall` из основного INI.
- **Решение:** переносить `ResetSound()` + `SaveSound()` в один `AddTask` на главный поток (аналогично `Choose()`).

### M3. Ложный `wall -` у 26% уличных звуков в логе, путаница меток `STREET`/`interior` в режиме `Room` и неполный `DescriptorOf()`
- **Лог `wall -`:** В [ExteriorSoundBridge.log](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.log) из `428` строк `STREET` ровно `111` (`26%`) имеют `wall -` — в основном короткие шаги (`489–843 мс`). Причина: `SoundTap::Take(300ms)` ([SoundTap.cpp:587-591](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L587-L591)) читает `muffleHz`/`reverb` из `muffled` с задержкой `300–800 мс`, когда звук уже уничтожен в `DestroyHook`. Нужно фиксировать `muffleHz`/`reverb` в `tracked[key]` в момент применения кривой (или перед удалением в `Unmuffle()`).
- **Инверсия терминологии в режиме `Room`:** [Director.cpp:255-285, 297-308](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L255-L285) логирует звуки загруженной комнаты как `STREET` (`sounds: street N`), а реальные уличные звуки как `interior` (`sounds: interior M`). Использовать динамическую метку `room ? "ROOM" : "STREET"` и `room ? "outside" : "interior"`.
- **Мелкие дефекты `Director.cpp`:** `MaxDistance(sound.output)` вызывается до 3 раз на звук ([Director.cpp:272, 274, 282](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L272-L282)); `DescriptorOf()` ([Director.cpp:154-170](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L154-L170)) не индексирует `BGSCompoundSoundDef` и при общем `.wav`/`.xwm` возвращает первый дескриптор.

### M4. Однодверный `FindExit()`, каскад переприкреплений `Room` в городах, одиночный `Room::refused` и `DropStrayLights()`
- [Director.cpp:352-395](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L352-L395): `FindExit()` запускается один раз в `Decide()` и никогда не переключает выходную дверь в больших многодверных интерьерах (Драконий Предел, таверны с задним входом); также пропущена проверка `IsMarker()` (есть в `FindEntrance()`).
- [Director.cpp:552-564](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L552-L564): при беге по рынку Вайтрана смена ближайшей двери вызывает 4 полных цикла `AttachNow`/`Release` за 16 секунд (пики до `15.6 мс` в [ExteriorSoundBridge.prev.log:709](file:///C:/Users/Alhimik/Documents/My%20Games/Skyrim%20Special%20Edition/SKSE/ExteriorSoundBridge.prev.log#L709)) — не хватает задержки/гистерезиса по скорости игрока (не загружать комнату, пока игрок бежит мимо двери).
- [Room.cpp:61, 150-156](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Room.cpp#L150-L156): `refused` хранит один `FormID`; две проблемные двери рядом будут по кругу сбрасывать блокировку друг друга (заменить на `unordered_map<FormID, time_point>`).
- [Room.cpp:333](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Room.cpp#L333): в `DropStrayLights()` проверять `state != CellState::kAttached && state != CellState::kAttaching`.

### M5. `Room::TryLock()` и `SearchDoorsHook`
- [Room.cpp:85-90](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Room.cpp#L85-L90): `Clock::now()` (`QueryPerformanceCounter`) вызывается на каждой итерации спинлока — лучше проверять таймер раз в `32–64` `_mm_pause()`.
- [Room.cpp:104-105](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Room.cpp#L104-L105): заменить непроверенный `static_cast<RE::TESObjectCELL*>(a_space)` на `a_space ? a_space->As<RE::TESObjectCELL>() : nullptr`.

### M6. Совместимость хуков и потокобезопасность флагов `Cells`
- [SoundTap.cpp:427-449](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L427-L449): `InstallEarly()` использует `HasBytes` + `AtEntry` — при наличии `E9`-хука другого аудиомода (`Audio Occlusion`, `BinauralX` и т.п.) шаги и `earshot` полностью отключатся (в отличие от call-site chaining).
- [Speech.cpp:58-63](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Speech.cpp#L58-L63): используется двухвариантное смещение `IsAE() ? a_aeOffset : a_seOffset` вместо `Hooks::Offset` (4 версии SE/AE); при этом `IsCall` безопасно отключит `Speech` при несовпадении, но поддержка `1.6.353` / `1.7.x` окажется неполной.
- [Cells.cpp:11-12](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Cells.cpp#L11-L12): `attaching` и `detaching` — обычные `bool`, читаемые из хуков; безопаснее сделать их `std::atomic<bool>` (или `thread_local bool`) и защитить RAII-гардом.

### M7. Ограничение `MAX_PATH`, null-проверка `ProcessLists` и синхронный `flush_on(info)`
- [Settings.cpp:13-17](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L13-L17): `GetModuleFileNameW` в буфер `MAX_PATH` без проверки усечения.
- [Director.cpp:203-216](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L203-L216): `OwnerOf()` обращается к `lists->highActorHandles` без `if (!lists)`.
- [main.cpp:21](file:///D:/SKSE_dev/ExteriorSoundBridge/src/main.cpp#L21): `log->flush_on(spdlog::level::info)` вызывает синхронный flush на диск на каждую строку звука (оправдано для probe-отладки, но к релизу стоит перевести на `warn`/`error`).

---

## Проблемы низкого приоритета (Low)

### L1. Рассинхрон версий, комментариев и документации
- Версия в [CMakeLists.txt:7](file:///D:/SKSE_dev/ExteriorSoundBridge/CMakeLists.txt#L7) — `0.4.2`, тогда как [config/meta.ini:3-4](file:///D:/SKSE_dev/ExteriorSoundBridge/config/meta.ini#L3-L4) и [docs/ARCHITECTURE.md:1](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/ARCHITECTURE.md#L1) указывают `0.2.0`, [README.md:3](file:///D:/SKSE_dev/ExteriorSoundBridge/README.md#L3) / [README.ru.md:5](file:///D:/SKSE_dev/ExteriorSoundBridge/README.ru.md#L5) — `0.4.0`, а [docs/Discription.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/Discription.md) (опечатка в имени файла) содержит устаревшую таблицу модулей.
- Комментарий [CMakeLists.txt:63](file:///D:/SKSE_dev/ExteriorSoundBridge/CMakeLists.txt#L63) и [README.md:50](file:///D:/SKSE_dev/ExteriorSoundBridge/README.md#L50) / [README.ru.md:50](file:///D:/SKSE_dev/ExteriorSoundBridge/README.ru.md#L50) утверждают, что существующий INI не перезаписывается, тогда как [CMakeLists.txt:71](file:///D:/SKSE_dev/ExteriorSoundBridge/CMakeLists.txt#L71) вызывает `copy_if_different` (перезаписывает, как и задумано с `0.4.0` по [CHANGELOG.md](file:///D:/SKSE_dev/ExteriorSoundBridge/docs/CHANGELOG.md#L27)).

### L2. Сырые смещения `BSXAudio2GameSound`, хардкод `48000.0f` и эвристика `Valid()`
- В [SoundTap.cpp:54-68, 206-210](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L206-L210) стоит добавить `static_assert(offsetof(RE::BSXAudio2GameSound, ...) == ...)` для страховки от изменений в CommonLibSSE-NG.
- [SoundTap.cpp:532](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L532): константа `48000.0f` даёт сдвиг частоты среза ~8% на системах с выходом `44.1 кГц`.
- [SoundTap.cpp:95-98](file:///D:/SKSE_dev/ExteriorSoundBridge/src/SoundTap.cpp#L95-L98): `Valid()` отсекает любые валидные звуки в радиусе `1.0` от `(0,0,0)` вместо проверки флага `BSGameSound::Flags::PositionSet` (`+0x5C`, бит 20).

### L3. Мелкие недочёты кода и логов
- [Director.cpp:369](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L369): неиспользуемая переменная `const auto inside = a_ref->GetPosition();`.
- [Settings.cpp:191](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Settings.cpp#L191): при ошибке `MoveFileExW` файл `ExteriorSoundBridge.user.ini.tmp` не удаляется.
- [Director.cpp:545](file:///D:/SKSE_dev/ExteriorSoundBridge/src/Director.cpp#L545): `leads into {} {:08X}` без `po3_Tweaks` (или для безымянных ячеек) печатает FormID дважды (`0001605E 0001605E`, видно в логе).

### L4. Отсутствие unit-тестов чистой логики
- Парсинг и интерполяция (`Settings::Points`, `Settings::MufflePart`), геометрия (`DoorMapping`, `Footprint`, проверка `overlaps`) и `Weather::Amount` не зависят от движка игры. Небольшой набор автономных C++-тестов мгновенно выявил бы дефекты **C2** и **H2** до запуска игры.

---

## Рекомендуемый порядок исправлений

1. **P0 (стабильность и рабочая `sMuffleCurve`):**
   - **C1 + H1** (унифицированный перенос управления кривыми/жизненным циклом `Muffle` в звуковой поток через vfunc `0x0D` или выравнивание + quarantine-освобождение и инициализация кривых в `Hold()`).
   - **C2 + H2** (trim в `Settings::Points()`, сохранение `sMuffleCurve` в `SaveSound()`, исправление перезаписи `fReverb*` в `ReadSound()`).
   - **C3 + H6** (единый сброс `Director` из `ResetGameHook`/`kNewGame`/`kPreLoadGame`/`BeforeTrip()` + очистка `movedImpacts` и атомарная синхронизация позиции слушателя).
   - **C4 + C5** (null-проверка `loadedData`, реентерабельный `LargeRefCellHook`, контроль слота и очистка `LightScene::holding`).
2. **P1 (корректность звука, физики NPC и совместимости):**
   - **H3** (`KeepOnGround()` ограничить `Holds(cell)` и дать выход из `held`, исправить `probed > 0` в `GroundUnderStreet()` и `rigid->world == havok` в `RestoreStilled()`).
   - **H4** (погода в интерьерах с `sky mode 2` по проверке `skySoundList` + безопасный обход `conditions` без мутации глобального `TESForm`).
   - **H5 + H7** (реальная работа `fTalkDistance` и fallback-FormID для `AmbienceCategories()` без `po3_Tweaks`).
3. **P2 (UX, диагностика, документация и тесты):**
   - **M1–M7** (`Text::Use` для `"ru"`, `ResetSound` через `AddTask`, `wall` в `tracked`, метки `ROOM`/`STREET`, задержка переключения комнат при беге, `refused` map, `TryLock` batch spin).
   - **L1–L4** (выравнивание версий/комментариев/README, `static_assert(offsetof(...))`, unit-тесты парсера и математики).
