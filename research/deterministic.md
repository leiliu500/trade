# Deterministic coordinator, policy version 1

No LLM calls, embeddings, or tokens. Both assets use the same deterministic
algorithm with separate data and experiment memory.

1. Retrieve at most eight completed prior experiments whose last observation
   precedes the current batch, for the same asset and execution context.
2. Allocate up to twelve candidate slots to previously profitable training
   leaders and neighboring buffer/stop configurations.
3. Fill the remaining slots using a reproducible permutation of the 420 bounded
   candidates, seeded by the batch start and asset. Total budget: 48 candidates.
4. Fit and evaluate using the same tools, costs and promotion requirements as
   the LLM coordinator. Freeze at 14,400 training frames. Later test results
   cannot change the selected winner.
5. Persist previews, failures, final decisions and context. Never use inactive
   periods or a zero-trade result as evidence of profitability.
