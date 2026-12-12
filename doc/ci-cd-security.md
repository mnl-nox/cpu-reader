# Segurança de CI/CD e cadeia de fornecimento

## Objetivo

Tratar workflows, runners, dependências de Actions, artefatos e permissões do GitHub como parte da superfície de ataque do produto. Uma pipeline comprometida pode modificar código, publicar artefatos adulterados ou expor credenciais.

## Modelo de ameaça

| Ativo | Ameaça | Controle esperado |
|---|---|---|
| Código-fonte | PR malicioso ou alteração não revisada | PR obrigatório, revisão e checks |
| GITHUB_TOKEN | Token com privilégios excessivos | permissions mínimo por workflow/job |
| Actions de terceiros | Tag mutável ou ação comprometida | SHA completo verificado e Dependabot |
| Runner | Persistência ou exfiltração | Runner hospedado/efêmero, sem secrets em PR |
| Artefato | Binário não rastreável ou trocado | Build identificado por commit, logs e retenção limitada |
| Release | Publicação antes dos testes | Job de publicação dependente de validação |
| GitHub Pages | Deploy a partir de branch de teste | Deploy apenas a partir de main |

## Política de workflows

1. Workflow padrão começa com permissões de leitura; elevação é concedida somente ao job que precisa dela.
2. Workflows de pull_request não recebem segredos de publicação.
3. Não usar pull_request_target para executar código de PR.
4. Actions de terceiros devem ser fixadas em SHA completo, com comentário de versão e origem verificada.
5. Não interpolar diretamente dados não confiáveis em scripts shell. Preferir variáveis de ambiente e validação.
6. Jobs de build/teste não publicam releases nem alteram branches.
7. Deploy Pages é permitido somente em push para main.
8. A publicação exige sucesso da CI principal, auditoria de distribuições e validação Docker/Podman/Kubernetes para o mesmo SHA. O workflow `version-tag.yml` cria a tag anotada e publica a GitHub Release na mesma execução.
9. Dependências de Actions são revisadas periodicamente por Dependabot.
10. Logs e artefatos não devem conter tokens, credenciais, dados pessoais ou inventário desnecessário do host.

## Pipeline de referência

~~~text
pull_request / push
        |
        v
  build + unit tests
        |
        +----> GCC / Clang
        +----> ARM64
        +----> ARMv7 / QEMU
        +----> ncurses PTY smoke test
        +----> sanitizers / hardening
        +----> Cppcheck
        +----> package smoke tests
        +----> website validation
        |
        v
   review + required checks
        |
        v
      merge main
        |
        +----> GitHub Pages deploy
        |
        v
  exact-SHA validation gates
        |
        v
  annotated semantic tag
        |
        v
  GitHub Release publication
  (same workflow execution)
~~~

## Evidência de validação

Toda alteração de código ou workflow deve registrar:

- SHA do commit testado.
- Workflow e run ID.
- Runner, arquitetura e compilador.
- Comandos efetivamente executados.
- Resultado de cada job e step.
- Avisos, skips e testes condicionais.
- Artefatos gerados e hash SHA-256, quando aplicável.

Um resultado success de workflow não significa que todos os testes concebíveis foram executados. Skips, condições if, jobs não disparados e cobertura de arquitetura devem ser explicitados.

## Gates de integração

- Build sem warnings novos relevantes.
- Testes funcionais aprovados.
- Sanitizers aprovados para caminhos cobertos.
- Hardening e análise estática aprovados.
- Teste de terminal interativo aprovado em PTY.
- Website com referências locais válidas, landmarks e textos alternativos.
- Revisão de segurança de mudanças em .github/workflows/, scripts e código privilegiado.
- Nenhuma credencial ou segredo em diff, logs ou artefatos.

## Operações administrativas fora do código

A proteção de branch, exigência de reviews, bloqueio de force-push, exigência de checks e regras de bypass são configurações do repositório. A presença de um workflow não prova que essas políticas estejam habilitadas. Confirme-as em **Settings → Branches / Rulesets** e registre a configuração efetiva.

## Referências de segurança

- GitHub Actions secure use: https://docs.github.com/en/actions/reference/security/secure-use
- OWASP GitHub Actions Security Cheat Sheet: https://cheatsheetseries.owasp.org/cheatsheets/GitHub_Actions_Security_Cheat_Sheet.html
- OWASP DevSecOps Repository Hardening: https://owasp.github.io/DevSecOpsGuideline/2-Process/2-2-Develop/2-2-1-Pre-commit/2-2-1-4-Repository-Hardening/
- OpenSSF Scorecard: https://github.com/ossf/scorecard

## Estado

Este documento define critérios de engenharia. A evidência de conformidade deve ser obtida dos arquivos de workflow, configurações de repositório e logs reais de cada execução. Não declarar uma configuração como habilitada sem leitura/verificação da configuração correspondente.


## Auditoria do repositório — 2026-12-10

A consulta de metadados da branch main retornou protected=false e protection.enabled=false. A consulta de rulesets do repositório retornou uma lista vazia. Portanto, **não há proteção de branch ou ruleset ativo impondo os checks antes do merge** neste snapshot.

Os workflows executam e registram resultados, mas o GitHub não os exige como condição de integração enquanto essa proteção não for habilitada. O endpoint de administração de branch protection não estava disponível para alteração pela integração conectada; nenhuma configuração administrativa foi modificada.

### Ação administrativa pendente

Em Settings → Rules → Rulesets, criar um ruleset ativo para main com:
- exigir pull request antes do merge;
- exigir pelo menos uma aprovação independente, se houver revisores disponíveis;
- exigir os checks de GCC, Clang, ARM64, ARMv7/QEMU, Cppcheck, sanitizers/hardening, GTK4 Debian package e auditoria Ubuntu/Fedora/Alpine;
- exigir resolução de conversas;
- bloquear force-push e exclusão da branch;
- restringir bypass administrativo ao mínimo necessário.

Não exigir o check do Pages em todos os PRs, pois o workflow de publicação só é acionado quando arquivos do site ou do próprio workflow Pages mudam.


## Pipeline de containers e releases — estado implementado

O workflow `container-validation.yml` executa build/teste Docker e Podman, verifica dependências da imagem runtime e cria um cluster kind para executar `deploy/kubernetes/validation-job.yaml`. O Job Kubernetes é deliberadamente restrito: UID/GID não privilegiado, root filesystem somente leitura, sem hostPID/hostPath, sem capabilities adicionais e sem token de ServiceAccount. Essa validação não concede acesso à telemetria do host.

O workflow `version-tag.yml` só calcula uma versão depois de observar conclusão bem-sucedida dos workflows `Continuous integration`, `Linux distribution audit` e `Container and Kubernetes validation` para o SHA do push em `main`. Commits `feat:` incrementam MINOR; `fix:`, `bugfix:` e `refactor:` incrementam PATCH; outros tipos não criam tag. A tag e a GitHub Release são criadas no mesmo workflow porque um tag push autenticado por `GITHUB_TOKEN` não deve depender de um segundo evento de Actions. O changelog `[Unreleased]` é a fonte primária das notas.
