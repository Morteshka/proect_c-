Как проверить звук отдельно от игры

Игра воспроизводит уже импортированные звуки из Content. Для прослушивания готовой сцены собирать tw-audio не нужно

Если меняешь звук, начни с cues.cpp. Там заданы границы фрагментов, громкость и смешивание дорожек. В main.cpp перечислены имена наборов, которые принимает утилита


Сборка из корня проекта

cmake -S Tools/AudioNative -B Saved/AudioNativeBuild
cmake --build Saved/AudioNativeBuild --config Release

Для сборки нужны CMake и MSVC. Пути к RapidJSON и libsndfile заданы в CMakeLists.txt относительно UE_ENGINE_DIR. Если Unreal Engine 5.8 установлен на другом диске, укажи его папку Engine через параметр CMake -DUE_ENGINE_DIR


Как послушать звук шкафа

Saved/AudioNativeBuild/Release/tw-audio.exe wardrobe_foley . Saved/AudioPreview

Точка задаёт корень проекта. Последний аргумент указывает, куда записать пробные WAV. Если его пропустить, утилита будет писать в рабочие каталоги

Для сцены со шкафом получатся S_WardrobeDrag и S_CrackCloth. Для пробуждения выбери bed_wake_foley, для звука щита shield_foley. Ещё два набора называются mine_audio и citadel_fire_audio

Перед повторным импортом сверь имена пакетов с Tools/Content/imports.json. Файлы из Saved/AudioPreview сами в игру не попадут


Проверка результата

ctest --test-dir Saved/AudioNativeBuild -C Release --output-on-failure

Тест создаёт WAV в каталоге сборки и сравнивает контрольные суммы с эталонами в verify.cmake
