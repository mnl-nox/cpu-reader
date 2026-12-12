# Versionamento e publicação de Releases

## Política de versão

O CPU Reader usa Semantic Versioning (SemVer) com prefixo `v`:

- `vMAJOR.MINOR.PATCH`: versão estável.
- `vMAJOR.MINOR.PATCH-alpha.N`, `-beta.N` ou `-rc.N`: pré-lançamentos.
- **MAJOR**: mudança incompatível no contrato público.
- **MINOR**: funcionalidade retrocompatível.
- **PATCH**: correção retrocompatível.

O workflow automático reconhece `feat:` como MINOR; `fix:`, `bugfix:`, `refactor:` e `perf:` como PATCH; e qualquer tipo convencional com `!` no cabeçalho ou `BREAKING CHANGE:` no corpo como MAJOR. Tipos semânticos que não correspondem a essas regras não criam tag.

Não mova, sobrescreva ou reutilize tags publicadas. Cada tag deve apontar para o commit exato que passou pelos gates exigidos. Tags de pré-lançamento não participam do cálculo da próxima versão estável.

## Pipeline de integração e publicação

A automação está em `.github/workflows/`:

| Workflow | Responsabilidade | Gate |
|---|---|---|
| `ci.yml` | GCC/Clang, testes funcionais, ncurses/PTY, sanitizers, hardening, ARM/QEMU, GTK4 e pacote Debian | Obrigatório |
| `distro-audit.yml` | Build e smoke test em Ubuntu, Fedora e Alpine | Obrigatório |
| `container-validation.yml` | Build/teste Docker e Podman, dependências runtime e Job Kubernetes via kind | Obrigatório |
| `pages.yml` | Validação e publicação do site estático | Não é gate de release binária |
| `version-tag.yml` | Aguarda os gates, calcula a próxima versão, cria tag e publica GitHub Release | Publicação automática |

### Fluxo automático

1. Uma alteração é revisada e integrada à branch `main`.
2. Os workflows de CI, auditoria de distribuições e validação Docker/Podman/Kubernetes executam para o commit integrado.
3. O workflow `version-tag.yml` consulta as execuções associadas ao **mesmo SHA** e aguarda todas as três concluírem com sucesso. Falha, ausência de execução ou timeout bloqueiam a publicação.
4. O assunto do commit convencional determina se há versionamento automático:
   - `feat:` ou `feat(escopo):` → incremento MINOR.
   - `fix:`, `bugfix:`, `refactor:` ou `perf:` → incremento PATCH.
   - qualquer tipo com `!` no cabeçalho ou `BREAKING CHANGE:` no corpo → incremento MAJOR.
   - `docs:`, `ci:`, `test:` e outros tipos não versionáveis → não criam tag.
5. A automação cria uma tag anotada e imutável no SHA validado.
6. **Na mesma execução**, publica a GitHub Release usando a seção `[Unreleased]` de `CHANGELOG.md`; se a seção estiver vazia, usa as notas geradas pelo GitHub.
7. Reexecuções são idempotentes: se a tag ou Release já existir, a automação não cria uma duplicata.
8. O workflow baixa o artefato `cpu-reader-deb` da execução CI aprovada, anexa o pacote `.deb` à GitHub Release e publica um arquivo `.sha256` para verificação de integridade.

A publicação é fail-closed: nenhum gate obrigatório pode ser ignorado para produzir uma versão. O push da tag usa `GITHUB_TOKEN`; por isso a criação da GitHub Release ocorre no próprio workflow de versionamento, sem depender de um segundo workflow disparado pelo evento de tag.

## Como escrever commits versionáveis

Use Conventional Commits nos títulos dos commits que chegam à `main`:

~~~text
feat(process): add process tree navigation
fix(telemetry): reject malformed counter data
refactor(parser): isolate procfs parsing
docs(api): clarify snapshot ownership
ci(release): improve publication gate
~~~

Evite usar `feat:` para documentação, metadados ou alterações sem funcionalidade entregue. O tipo do commit influencia a versão publicada automaticamente.

## Changelog e notas de versão

- Registre mudanças destinadas ao usuário em `CHANGELOG.md`, na seção `[Unreleased]`.
- Organize as entradas em `Added`, `Changed`, `Fixed`, `Security` e `Known limitations`, conforme aplicável.
- Não registre como entregue um recurso apenas planejado.
- Descreva limitações da API/ABI beta, plataformas e métricas opcionais.
- Após uma Release, mova o conteúdo publicado para uma seção versionada em uma alteração subsequente; não edite notas de uma versão já publicada sem justificativa documentada.

## Pré-lançamentos

Pré-lançamentos são operações manuais e deliberadas. Crie a tag anotada somente a partir de um commit revisado e validado. A automação atual publica binários estáveis `.deb` para x86_64; pré-lançamentos manuais não devem presumir que receberão os mesmos artefatos automaticamente:

~~~sh
git tag -a v1.0.0-beta.2 -m "CPU Reader v1.0.0-beta.2"
git push origin v1.0.0-beta.2
~~~

Depois, verifique a publicação e os artefatos diretamente na página de Releases. Não use pré-lançamentos para contornar gates da versão estável.

## Verificação pós-publicação

Para cada Release, confirme:

1. A tag aponta para o SHA que passou pelos gates.
2. A GitHub Release existe e contém notas coerentes com o changelog.
3. Os workflows obrigatórios estão verdes para aquele SHA.
4. Para releases estáveis geradas pelo workflow, confirme o pacote Debian `.deb` anexado e seu checksum `.sha256`; o pacote atual é construído no runner Linux x86_64 do job de CI. Outras arquiteturas ainda não são publicadas como binários oficiais.
5. A documentação não promete compatibilidade, ABI estável ou cobertura que ainda não foi validada.

Links operacionais:

- [Releases publicadas](https://github.com/mnl-nox/cpu-reader/releases)
- [Tags](https://github.com/mnl-nox/cpu-reader/tags)
- [Execuções de Actions](https://github.com/mnl-nox/cpu-reader/actions)
- [Política de segurança](SECURITY.md)

Um artefato temporário de Actions, um pacote construído localmente e a publicação do site via GitHub Pages **não** equivalem a uma GitHub Release versionada. A GitHub Release estável automatizada inclui o pacote Debian x86_64 e checksum SHA-256; não implica ainda publicação de RPM, APK, imagens OCI ou binários para outras arquiteturas.
