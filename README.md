# State Machine (MealKit module)

A source module for [MealKit](https://github.com/MealKit-Engine/MealKit) games: nested states for modes that last (boss phases, stun, berserk), with shared conditions written once on the parent state. Docs: [docs/index.md](docs/index.md).

```
tools\module.ps1 add -Project <your project> hfsm
```

Tests (not copied into projects): `cmake -S tests -B build/tests -G Ninja -DMEALKIT_ROOT=<engine> -DMEALKIT_HEADLESS_ONLY=ON`, then build and run `hfsm_tests`.
To publish: push a `v<version>` tag that matches `version` in `module.txt`, then add `entries/hfsm.txt` to [MealKit-Modules](https://github.com/MealKit-Engine/MealKit-Modules) in a pull request.

MIT license.
