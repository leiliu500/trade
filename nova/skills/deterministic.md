# Deterministic specialists

Fixed tools: validate_quote → update_asset_features → evaluate_policy → select_contract → risk_and_cash_check → queue_paper_intent → fill_on_later_quote → attribute_outcome.

The C quote function uses preallocated arrays. It performs no heap allocation, lock, network, file or database operation. Each market owns its features, two agent records, one portfolio position and persistent outcome memory. Deterministic and AI agents alternate priority after a completed trade; one cannot duplicate the other's position.

There is no positive-history prerequisite, lifetime exploratory-loss allowance, or many-stage promotion gate. Twenty quotes and twenty seconds establish initial features. Risk limits, executable-size checks and data freshness still apply. Every evaluated skip is counted and shown. Counters count evaluations, not independent missed opportunities.
