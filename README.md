# Tunnel War

Тактическая стратегия на C++ и Unreal Engine 5.8. Игрок отдаёт приказ отряду, а бойцы ищут дорогу по шахте, копают проходы и выносят раненых к медикам

В кампании события задают файлы миссий. В сражении две стороны делят три точки и тратят припасы на подкрепления. Для проверки одного эпизода удобнее открыть песочницу и расставить бойцов вручную

[Запуск](#быстрый-старт) · [Устройство игры](DOCS/ProjectOverview.md) · [Карта проекта](DOCS/ProjectMap.md) · [Презентация](DOCS/defense/TunnelWar.pdf)

[![Tunnel War](DOCS/figures/front.png)](DOCS/defense/TunnelWar.pdf)

## Быстрый старт

Для Windows нужны Unreal Engine 5.8 и Visual Studio с компонентами разработки игр на C++. После клонирования сначала собери модуль редактора. Открой PowerShell в папке с TunnelWar.uproject и выполни

```powershell
$build = 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat'
& $build TunnelWarEditor Win64 Development "-Project=$((Resolve-Path .\TunnelWar.uproject).Path)" -WaitMutex
```

После сборки запусти игру в окне 1600 × 900

```powershell
& '.\Играть (в окне).bat'
```

Для полного экрана открой «Играть (весь экран).bat». Оба файла рассчитаны на стандартную установку движка на диске C. При другом пути открой TunnelWar.uproject из редактора и нажми Play. До запуска стартовая карта Entry пустая

Для работы из Visual Studio выбери Generate Visual Studio project files в контекстном меню TunnelWar.uproject. Открой TunnelWar.sln и выбери Development Editor и Win64

## От щелчка до первого шага

![Как отряд получает приказ](DOCS/figures/order.svg)

Вся логика матча работает внутри Unreal. [TWGameMode](Source/TunnelWar/TWGameMode.cpp) создаёт мир, ведёт счёт и хранит припасы сторон. [TWPlayerController](Source/TunnelWar/TWPlayerController.cpp) принимает приказ игрока. [TWAICommander](Source/TunnelWar/TWAICommander.cpp) выбирает задачи для компьютерного отряда

[TWDigGrid](Source/TunnelWar/TWDigGrid.cpp) сообщает цену прохода через клетку. [TWPathfinder](Source/TunnelWar/TWPathfinder.cpp) ищет путь алгоритмом A*. Затем [TWUnit](Source/TunnelWar/TWUnit.cpp) идёт по точкам маршрута и решает, когда остановиться для копания

При стандартных настройках прямой шаг стоит 10, диагональный 14, вход в породу 50. Если за стеной остался один свободный шаг, такой маршрут стоит 60. Обход за четыре прямых шага дешевле, за восемь дороже. Цены нужны для сравнения маршрутов, время работы у стены считается отдельно

## Кто вынесет раненого

![Этапы переноски](DOCS/figures/carry.svg)

В песочнице поставь двух медиков одной стороны на разном расстоянии от бойца. Когда свободный союзник поднимет раненого, метод UpdateCarry выберет ближайшего активного медика. Часовой останется на посту

При выборе медика игра сравнивает расстояния по прямой. Если ближний стоит за длинной стеной, путь к нему может оказаться длиннее, чем ко второму. Это ограничение удобно проверить на том же примере, переместив одного медика за угол

## Как считается захват

[TWCapturePoint](Source/TunnelWar/TWCapturePoint.cpp) считает активных бойцов в круге. При встрече двух сторон или появлении гуля захват останавливается. Без противника скорость растёт до трёх бойцов. Чтобы отобрать чужую точку, сначала надо довести шкалу до нуля

При счёте 2 против 1 обе стороны получают доход, но только сторона с одной точкой теряет боевой дух из-за перевеса. Этот расчёт находится в TickEconomy

## Отряды и фракции

<p align="center">
  <img src="DOCS/figures/KingsLeave_engineer.png" width="30%" alt="Инженер фракции Отпуск короля">
  <img src="DOCS/figures/QueensDecree_shield.png" width="30%" alt="Щитовик фракции Декрет королевы">
  <img src="DOCS/figures/Infected_QueensDecree_b.png" width="30%" alt="Заражённый в форме Декрета">
</p>

Слева направо видны инженер «Отпуска короля», щитовик «Декрета королевы» и заражённый. Это крупные планы исходных моделей. В [TWTypes.h](Source/TunnelWar/TWTypes.h) класс отвечает за роль, а фракция определяет сторону бойца

[Исходники моделей](Tools/CharGen/README.md) · [Проверка анимаций](Tools/CharGen/NEXT_STEPS_v4.md)

## Что происходит в кампании

![Софья передаёт список на станции Март](DOCS/figures/station.png)

На станции Март Софья передаёт список во время эвакуации. Сцена записана в [ch3c.json](Story/ch3c.json). Условия событий и порядок действий разбирает [TWStory.cpp](Source/TunnelWar/TWStory.cpp)

В [списке кампании](Story/campaign.json) десять миссий. После третьей главы идёт пятая. Её можно открыть отдельно благодаря настройке StandaloneChapters в [DefaultGame.ini](Config/DefaultGame.ini)

[Как читать сценарий миссии](Tools/Story/README.md) · [Звуки сцен](Tools/AudioNative/README.md)

## Что сохраняется

![Как игра запоминает прогресс и страницы блокнота](DOCS/figures/profile.svg)

«Продолжить сюжет» запускает первую незавершённую миссию с начала. Состояние боя посреди миссии в профиль не попадает. Если Иван уже сделал запись, [блокнот](Source/TunnelWar/TWStory.cpp) сохранит её отдельно

Для переноса профиля закрой игру и скопируй оба файла. У редактора это `Saved/TWJournal.json` и `Saved/Config/WindowsEditor/GameUserSettings.ini`

## Управление

Выбери бойца левой кнопкой мыши или обведи нескольких рамкой. Shift добавляет бойца к группе. Правая кнопка отдаёт приказ, X останавливает отряд

WASD двигают камеру, Q и E поворачивают её, колесо меняет масштаб. Esc или P открывают паузу. F11 или Alt и Enter переключают режим экрана

Начальные привязки лежат в [DefaultInput.ini](Config/DefaultInput.ini)

## Документация

[Архитектура и сохранения](DOCS/ProjectOverview.md) · [Папки и ключевые файлы](DOCS/ProjectMap.md) · [Перенос проекта](DOCS/FileAudit.md)

[Ревизия C++](DOCS/CppReview.md) · [Предложения по коду](DOCS/FinalCppReview.md) · [Что удалили и почему](DOCS/RemovedFeatures.md)

[Маршрут проверки в игре](Tools/CharGen/PLAN_s8.md) · [Tunnel War](DOCS/defense/TunnelWar.pdf)
