#pragma once

#include <string_view>

namespace tmon {

// A short run in the same shape as llm's training log lines.
inline constexpr std::string_view kSampleLog =
    "2026-12-03 12:23:39.992 epoch 1 step 1470 loss 0.675612 lr 0.0002463955 grad_norm 0.184274\n"
    "2026-12-03 12:24:17.447 epoch 1 step 1480 loss 0.668187 lr 0.00024571718 grad_norm 0.228397\n"
    "2026-12-03 12:24:54.612 epoch 1 step 1490 loss 0.621612 lr 0.00024503568 grad_norm 0.178981\n"
    "2026-12-03 12:25:31.806 epoch 1 step 1500 loss 0.622213 lr 0.00024435102 grad_norm 0.161431\n"
    "2026-12-03 12:26:09.698 epoch 1 step 1510 loss 0.630267 lr 0.00024366322 grad_norm 0.152608\n"
    "2026-12-03 12:26:46.895 epoch 1 step 1520 loss 0.644350 lr 0.00024297232 grad_norm 0.131632\n"
    "2026-12-03 12:27:24.288 epoch 1 step 1530 loss 0.639004 lr 0.00024227833 grad_norm 0.145502\n"
    "2026-12-03 12:28:00.124 epoch 2 step 1540 loss 0.672146 lr 0.00024158132 grad_norm 0.186141\n"
    "2026-12-03 12:28:36.050 epoch 2 step 1550 loss 0.604821 lr 0.00024088126 grad_norm 0.167676\n"
    "2026-12-03 12:29:11.946 epoch 2 step 1560 loss 0.623214 lr 0.00024017821 grad_norm 0.152022\n"
    "2026-12-03 12:29:47.850 epoch 2 step 1570 loss 0.622919 lr 0.00023947218 grad_norm 0.185336\n"
    "2026-12-03 12:30:23.645 epoch 2 step 1580 loss 0.616562 lr 0.00023876324 grad_norm 0.221046\n"
    "2026-12-03 12:30:59.638 epoch 2 step 1590 loss 0.620887 lr 0.00023805138 grad_norm 0.192694\n"
    "2026-12-03 12:31:35.620 epoch 2 step 1600 loss 0.602236 lr 0.00023733662 grad_norm 0.182052\n";

}  // namespace tmon
