/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __SOC_REALTEK_RTD1185_RPC_H
#define __SOC_REALTEK_RTD1185_RPC_H

#include <linux/types.h>

#define RTD1185_RPC_AUDIO	0
#define RTD1185_RPC_VIDEO	1

bool rtd1185_rpc_ready(void);
int rtd1185_rpc_call(int target, u32 cmd, u32 p1, u32 p2, u32 *result);

#endif
