# RAMFlux Roadmap — Rumo ao Melhor Orquestrador de Memória do Windows

> Visão: ser o `Process Lasso + RAMMap + ISLC` em um só, mas inteligente, seguro e comprovadamente eficaz.
>
> **Status: v2.57.0 (dez/2026)** - checkboxes atualizados contra o código real; itens parciais estão anotados.

## Matriz Esforço x Impacto

| Ideia | Impacto | Esforço | Fase | Status |
|-------|---------|---------|------|--------|
| CI: windeployqt + teste MSI em VM limpa | Alto (evita bug Brotli) | Baixo | 2.52 | Feito (CI corrigado + workflow noturno instala o MSI e roda `--benchmark`) |
| Portable ZIP + CLI `--json` | Alto | Baixo | 2.52 | Feito |
| Off-UI thread (M1/M2) | Alto (fim dos travamentos) | Médio | 2.52 | Feito |
| Standby por prioridade (não só limpar) | Muito Alto | Médio | 2.52 | Feito (política 0-7; prioridade 0 + demote/trim de ociosos; residentes 1-7 só purge completo >=90) |
| Reversão transacional + teste de caos | Alto | Médio | 2.52 | Feito (journal write-ahead + recuperação de crash + `TestTransactionJournal`/`TestQosRollback`) |
| Páginas frias / memory priority | Alto | Baixo | 2.52 | Feito (`ColdPagePolicy` + memory priority VERY_LOW antes do trim; `OfferVirtualMemory` entre processos não é viável) |
| Timeline de memória + explicabilidade | Alto | Médio | 2.53 | Feito |
| HeuristicEngine preditivo (60s) | Muito Alto | Alto | 2.53 | Feito |
| Perfis auto-aprendidos por exe | Muito Alto | Alto | 2.53 | Feito (`AutoProfileLearner`: 3 execuções, avg > 1 GB, peak > 2 GB → `PAGE_PRIORITY_LOW`) |
| Métrica "MB sem hard faults" | Alto | Baixo | 2.53 | Feito (percentuais + `hardFaultsDelta`/`standbyReclaimedBytes` absolutos) |
| Dedup COW real | Muito Alto | Muito Alto | 3.0 | Pendente (scanner detection-only honesto; não compartilha páginas) |
| NUMA/cache-aware dinâmico | Alto | Alto | 3.0 | Parcial (rebalance por node; sem LLC/thread affinity) |
| WSL2/vmmem + VRAM orchestration | Médio | Médio | 3.0 | Pendente |
| Testes automatizados + CI executando | Alto | Médio | 2.55 | Feito (`RAMFluxTests`/QtTest + CTest no CI e no noturno) |

---

## Fase 1 — v2.52 Fundação Sólida (concluída em grande parte)

### 1. Confiabilidade Primeiro
- [x] **CI blindado:** `windeployqt6` + MSI + portable ZIP + smoke CLI (`--report`, `--status`, `--config`, `--profile`, `--export`) rodam no CI; workflow noturno (`nightly-benchmark.yml`) instala o MSI em `windows-latest` limpo e roda `RAMFlux.exe --benchmark --bench-no-pressure --json`
- [x] **Reversão 100%:** journal transacional write-ahead (`TransactionJournal` em `QSettings`) para GameMode/MiningMode com recuperação de crash no `initialize()` (guarda de PID reutilizado por `verifyProcessName`) e restore garantido no `shutdown()` mesmo em apply parcial; teste de caos com crash simulado no meio do apply, JSON corrompido e PID morto/inacessível/reutilizado (`TestTransactionJournal`) e fuzz determinístico em `MemoryQoS` cobrindo rollback de page/IO/efficiency/firewall com falhas injetadas + retry (`TestQosRollback`)
- [x] **Off-UI thread:** coleta em `FluxTelemetry`/`MemoryCollector` fora da UI; UI consome `MemorySnapshot` via `EventBus`/`QtConcurrent` + `QFutureWatcher`

### 2. Orquestração Inteligente (não burra)
- [x] **Standby inteligente por prioridade 0-7:** `StandbyPriorityPolicy` decide alvo 0-7/demote/purge completo por pressão usando `standbyPriorityDistribution`; comando 5 (prioridade 0) + demote/trim de ociosos para alvos >0; páginas já em 1-7 exigem purge completo (apenas pressão crítica >=90) e a UI/logs documentam isso
- [ ] **OfferVirtualMemory (entre processos):** não é viável como descrito — `OfferVirtualMemory` não recebe handle de processo (atua só no próprio processo) e torna as páginas inacessíveis até `ReclaimVirtualMemory`. Alternativa real implementada: `ColdPagePolicy` (WS >= 100 MB, cold ratio >= 30%, ociosidade >= 60s, sem self/críticos) + `SetProcessInformation(ProcessMemoryPriority)` para baixar a prioridade de memória a `MEMORY_PRIORITY_VERY_LOW` antes do trim e restaurar depois (`trimColdPages`); a limitação está documentada no código e nos logs

### 3. Distribuição
- [x] **Portable ZIP:** `scripts/package_portable.ps1` + `build2/deploy` zipado
- [x] **CLI headless:** `RAMFlux.exe --optimize --json --once`, `--report --json`, `--status --json`, `--profile`, `--config show/set`, `--export <arquivo>`, `--benchmark --json`

---

## Fase 2 — v2.53 Inteligência (concluída em grande parte)

- [x] **Timeline:** `HistoryChart` com múltiplas séries (load/pressure/overlay) + marcadores `GAME`/`MINER` + label explicativo
- [x] **Explicabilidade:** `m_explainLabel` ("Pressão X% ..." + previsão 60s)
- [x] **Métrica honesta:** `BenchmarkRunner` reporta `hardFaultChangePct`, `standbyReductionPct`, `totalBytesRecovered`, `efficiencyScore` e os absolutos `hardFaultsDelta` (faults/s pós-opt menos baseline) e `standbyReclaimedBytes` (bytes) em JSON, Markdown, CLI e UI
- [x] **HeuristicEngine preditivo:** regressão linear em `faultTrend + standbyGB` → prever pressão 60s, agir antes (`PressurePredicted`)
- [x] **Perfis auto-aprendidos:** `AutoProfileLearner` rastreia execuções por exe; com `avgWorkingSet > 1GB` e `peak > 2GB` em 3 execuções o `FluxScheduler` cria regra persistente `PAGE_PRIORITY_LOW` no `ProcessRulesEngine` (com guarda de processos críticos, estado em `QSettings` e `--status`)
- [x] **Persistência QoS + regras:** regras de QoS persistidas em `QSettings` (`qosRules`/`qosEnabled`), com UI de adicionar/remover/limpar e export/import no `ConfigIO`

---

## Fase 3 — v3.0 Domínio (2-3 meses)

- [ ] **Dedup COW:** `VirtualAlloc2` + `MEM_WRITE_WATCH` + hash FNV — único no Windows consumer (hoje `MemoryDedup` é scanner **detection-only** honesto: `REAL_COW_DEDUP_IMPLEMENTED=false`, não compartilha/recupera páginas e a UI avisa isso)
- [ ] **NUMA dinâmico:** migrar threads com `SetThreadGroupAffinity` baseado em `LLC miss` via `NtQuerySystemInformation` (hoje `balanceNumaIfNeeded` só rebalanceia por node)
- [ ] **VRAM + WSL2:** `getVideoMemoryInfo()` já existe — orquestrar `vmmem` e VRAM juntos. Limitar `WSL2` via `.wslconfig` dinâmico
- [x] **Export/import de regras:** `ProcessRules` + QoS em JSON (`ConfigIO::exportToFile`/`importFromFile`, menu File > Export/Import)
- [ ] **Marketplace de regras:** pacotes assinados + compartilhamento pela comunidade

---

## Próximos lotes (evoluções)

- [x] **Lote 1 (v2.54.0):** single-instance da GUI, persistência + UI de regras QoS, `aiHeuristics` aplicado ao engine, CLI (`--status`, `--profile`, `--config`, `--export`, `--benchmark --json`), docs/licença sincronizadas, smoke CLI no CI
- [x] **Lote 2 (v2.55.0):** testes automatizados (`RAMFluxTests`/QtTest + CTest) e CI corrigido/executando; honestidade do dedup (scanner detection-only, estimativa `(k-1)*4KB`, aviso na UI/logs); métricas absolutas do benchmark (`hardFaultsDelta`, `standbyReclaimedBytes`); workflow noturno `--benchmark` com MSI instalado em runner limpo
- [x] **Lote 3 (v2.56.0):** perfis auto-aprendidos por exe (`AutoProfileLearner` → regra `PAGE_PRIORITY_LOW`), i18n (`TranslationManager` + `translations/ramflux_pt_BR.ts`, `--lang`/Configurações), SDK de plugins (`Docs/PLUGIN_SDK.md` + `sdk/example/ExamplePlugin.cpp`/`RamFluxExamplePlugin`), standby por prioridade 0-7 (`StandbyPriorityPolicy` + `standbyPriorityDistribution`/`selectiveStandbyClean` honesto + UI)
- [x] **Lote 4 (v2.57.0):** journal transacional + recuperação de crash (`TransactionJournal`, chave `transactionJournal` bloqueada em CLI/export/import, `pendingTransactions` no `--status`), reversão QoS com retry e EcoQoS original restaurado, testes de caos/Fuzz (`TestTransactionJournal`, `TestQosRollback` com `ping.exe` real), páginas frias com `ColdPagePolicy` + memory priority VERY_LOW (`trimColdPages`) e documentação honesta de que `OfferVirtualMemory` não atua entre processos

## Como medir sucesso

- **Hard faults/s < 20** sob carga (vs >100 sem RAMFlux)
- **Standby reclaim > 500MB sem aumentar faults**
- **Game 1% low FPS +5-10%** (vs sem otimização)
- **0 crashes em 30 dias** em 100 máquinas (telemetria opt-in)

Quer priorizar uma fase? Abra uma issue com `Fase 1` label.
