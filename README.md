# SmartHome UI

One repository, one main branch, two independently built, versioned and deployed products.

- [HMI](hmi/README.md): physical HMI; approved layouts and requirements preserved under hmi/docs/ and hmi/assets/.
- [Home Assistant](ha/README.md): responsive HA frontend; Climate Lab V0.6 is the first experimental product.
- [Shared design](shared/README.md): platform-neutral tokens and common assets.
- [Architecture decision](docs/architecture/monorepo.md): boundaries and release/deployment rules.

Experimental development. Neither a merge nor a shared-design change authorizes deployment. Backend services remain separate.
