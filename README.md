# SmartHome UI

A touch HMI for a smart electrical distribution cabinet (switchboard), mounted at the cabinet itself. Planned views cover energy overview, electrical topology and relay status with manual control, and climate and water maintenance. A companion Home Assistant frontend is developed in the same repository.

**Target hardware:** [Waveshare ESP32-S3-Touch-LCD-7](https://docs.waveshare.com/ESP32-S3-Touch-LCD-7) (800 × 480 capacitive touch display, ESP32-S3), firmware on ESP-IDF with LVGL 9.

> [!WARNING]
> **Draft repository.** This project is in active early development and it is not yet clear exactly what stage it is in. Expect incomplete features, breaking changes and unfinished documentation. Nothing here is a release, and nothing here is safe to flash to or deploy on real equipment without your own review.
>
> Once the project reaches a functional state, this repository will get official documentation. If the project looks interesting to you, watch or star the repository to stay in the loop.

One repository, one main branch, two independently built, versioned and deployed products.

- [HMI](hmi/README.md): physical HMI; approved layouts and requirements preserved under hmi/docs/ and hmi/assets/.
- [Home Assistant](ha/README.md): responsive HA frontend; Climate Lab V0.6 is the first experimental product.
- [Shared design](shared/README.md): platform-neutral tokens and common assets.
- [Architecture decision](docs/architecture/monorepo.md): boundaries and release/deployment rules.

Experimental development. Neither a merge nor a shared-design change authorizes deployment. Backend services remain separate.
