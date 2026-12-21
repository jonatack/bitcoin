Updated RPCs
------------
Signalling for BIP-125 RBF is not necessary for replacing transactions
because full-RBF is enabled by default on the network.

Therefore, the `replaceable` argument in several RPC requests has been
marked deprecated and for now users have the option to use
this argument via the `-deprecatedrpc=bip125` startup option.
Affected RPCs are `createrawtransaction`, `fundrawtransaction`,
`createpsbt`, `walletcreatefundedpsbt`, `send`, `sendtoaddress`,
`sendmany`, `sendall`, `bumpfee`, and `psbtbumpfee`. (#35433)
