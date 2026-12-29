Command-line interface
----------------------

- When multiple wallets are loaded, `bitcoin-cli -getinfo` now displays the
  sum of the listed wallet balances on a `Total` line, below a separator line,
  at the end of the `Balances` section. (#161)
