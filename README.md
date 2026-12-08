# Menu Studio

Dresses the scene around your character in Skyrim's menus: a clean void, a
stage, a background and studio lighting, over Show Player In Inventory's view.
SKSE plugin for Special Edition and Anniversary Edition.

https://www.nexusmods.com/skyrimspecialedition/mods/185362

## Requirements

* [CMake](https://cmake.org/)
	* Add this to your `PATH`
* [Vcpkg](https://github.com/microsoft/vcpkg)
	* Add the environment variable `VCPKG_ROOT` with the value as the path to the folder containing vcpkg
* [Visual Studio Community 2022](https://visualstudio.microsoft.com/)
	* Desktop development with C++

## User Requirements

* Skyrim SE 1.5.97, or AE 1.6.317 up to 1.6.1170. AE 1.7 is untested. VR is not supported.
* [SKSE64](https://skse.silverlock.org/) for your runtime
* [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
	* The SE or the AE database, whichever matches your game
* [Show Player In Inventory](https://www.nexusmods.com/skyrimspecialedition/mods/178689) 3.0.9 or newer, which puts your character in the menu for Menu Studio to dress
* [FLICK](https://www.nexusmods.com/skyrimspecialedition/mods/181603) 1.10.1 or newer, which Menu Studio and Show Player In Inventory both run on

## Building

```
git clone --recurse-submodules https://github.com/maartenharms/menu-studio.git
cd menu-studio
cmake --preset release
cmake --build build/release
```

## License

[GPL-3.0](LICENSE)
