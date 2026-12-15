# BassBlend

## Budowanie bez instalowania narzędzi (GitHub)
1. Załóż repozytorium na github.com i wgraj całą zawartość tego folderu (razem z `.github`).
2. Zakładka **Actions** → zadanie `build` (jeśli nie ruszyło samo: **Run workflow**).
3. Po zakończeniu pobierz artefakt **BassBlend-VST3**.

## Budowanie lokalnie
Visual Studio 2022 (pakiet C++), CMake i Git, potem w folderze projektu:

    cmake -B build -A x64
    cmake --build build --config Release

## Instalacja
Skopiuj cały folder `BassBlend.vst3` do `C:\Program Files\Common Files\VST3` i przeskanuj wtyczki w DAW.
