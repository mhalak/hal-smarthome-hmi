# ADR-001 — One repository, two UI products

Status: architectural direction.

## Decision

Use one `main` branch with independently built products. Product-specific code, requirements, tests and layouts live in `hmi/` and `ha/`; reusable source assets and design tokens live in `shared/`. The existing approved HMI designs are the visual baseline, not a request to redesign them. No separate backend migration.

## Build and release boundaries

| Change | HMI validation/build | HA validation/build |
| --- | --- | --- |
| hmi/ | yes | no |
| ha/ | no | yes |
| shared/ | yes | yes |
| shared tooling / workflow | affected products | affected products |

The product release processes are independent. Use separate tags (e.g. `hmi-v0.1.0`, `ha-v0.1.0`) and traceable artifacts. Each artifact records its source commit and shared design revision/content digest. HMI ships firmware and required device artifacts; HA ships only the frontend runtime bundle and dashboard definitions. Explicit allowlists are preferred to copying the source tree. Do not package the other product, credentials, backups or unnecessary private data. Do not deploy a git checkout of the entire repository.

## Deployment

Build and merge do not authorize deployment. Explicitly select the product, environment and exact artifact/commit; validate the target and obtain required owner approval. Rollback is independent for each product. No automatic cross-product deployments. For HA testing preserve unrelated dashboards, automations and controls. Production and physical hardware protection remain in force.

## Migration sequence

1. Preserve HMI source/docs/assets together and establish shared palette and HA skeleton.
2. Import and validate the exact Climate Lab V0.2 package; extract genuinely shared design assets without changing geometry.
3. Implement product-specific build and CI workflows, including shared-change validation; HMI firmware toolchain remains to be selected/implemented.
4. Implement and verify independent artifact packaging and release/deployment runbooks; deploy only the owner-authorized HA test version.

No firmware or HA build is claimed by the foundation alone. Existing relative HMI documentation links are preserved by moving docs and assets together.
