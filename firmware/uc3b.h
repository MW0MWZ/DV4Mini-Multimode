/*
 * AT32UC3B064 register definitions used by the DV4mini firmware.
 * Source: Atmel AT32UC3B Complete Datasheet, doc32059L (01/2012).
 * Only what the firmware uses is defined here.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef UC3B_H
#define UC3B_H

#include <stdint.h>

#define REG32(a) (*(volatile uint32_t *)(a))

/* ---- Memory map (datasheet 7.2) ---- */
#define FLASH_BASE        0x80000000u
#define USB_FIFO_BASE     0xD0000000u     /* 64 KB window per endpoint */

/* ---- CPU system registers (table 6-3: address = 4 x number) ---- */
#define SYSREG_SR         0
#define SYSREG_EVBA       4
#define SYSREG_ECR        16
#define SYSREG_COUNT      264
#define SR_GM_BIT         16              /* global interrupt mask */
#define SR_I0M_BIT        17

/* ---- Power Manager, 0xFFFF0C00 (table 9-5) ---- */
#define PM_BASE           0xFFFF0C00u
#define PM_MCCTRL         REG32(PM_BASE + 0x000)
#define PM_CKSEL          REG32(PM_BASE + 0x004)
#define PM_HSBMASK        REG32(PM_BASE + 0x00C)
#define PM_PBAMASK        REG32(PM_BASE + 0x010)
#define PM_PBBMASK        REG32(PM_BASE + 0x014)
#define PM_PLL0           REG32(PM_BASE + 0x020)
#define PM_PLL1           REG32(PM_BASE + 0x024)
#define PM_OSCCTRL0       REG32(PM_BASE + 0x028)
#define PM_POSCSR         REG32(PM_BASE + 0x054)
#define PM_GCCTRL(n)      REG32(PM_BASE + 0x060 + 4u * (n))
#define PM_RCAUSE         REG32(PM_BASE + 0x140)
#define PM_GPLP0          REG32(PM_BASE + 0x200)
#define PM_GPLP1          REG32(PM_BASE + 0x204)

#define PM_MCCTRL_MCSEL_MASK  0x3u
#define PM_MCCTRL_MCSEL_PLL0  0x2u
#define PM_MCCTRL_OSC0EN      (1u << 2)
#define PM_POSCSR_LOCK0       (1u << 0)
#define PM_POSCSR_LOCK1       (1u << 1)
#define PM_POSCSR_OSC0RDY     (1u << 7)
#define PM_GCLK_USBB          3           /* generic clock 3 feeds the USBB */

/* ---- Watchdog, 0xFFFF0D30 (11.6) ---- */
#define WDT_BASE          0xFFFF0D30u
#define WDT_CTRL          REG32(WDT_BASE + 0x00)
#define WDT_CLR           REG32(WDT_BASE + 0x04)
#define WDT_CTRL_EN       (1u << 0)
#define WDT_PSEL(n)       ((uint32_t)(n) << 8)
#define WDT_KEY1          0x55000000u
#define WDT_KEY2          0xAA000000u

/* ---- Interrupt controller, 0xFFFF0800 (12.6) ---- */
#define INTC_BASE         0xFFFF0800u
#define INTC_IPR(g)       REG32(INTC_BASE + 0x000 + 4u * (g))
#define INTC_IRR(g)       REG32(INTC_BASE + 0x100 + 4u * (g))
#define INTC_INTLEVEL(l)  ((uint32_t)(l) << 30)
#define IRQ_GROUP_SPI0    9
#define IRQ_GROUP_USBB    17

/* ---- Flash controller, 0xFFFE1400 (14.8) ---- */
#define FLASHC_BASE       0xFFFE1400u
#define FLASHC_FCR        REG32(FLASHC_BASE + 0x00)
#define FLASHC_FCMD       REG32(FLASHC_BASE + 0x04)
#define FLASHC_FSR        REG32(FLASHC_BASE + 0x08)
#define FLASHC_FCR_FWS    (1u << 6)
#define FLASHC_FSR_FRDY   (1u << 0)
#define FLASHC_FSR_LOCKE  (1u << 2)
#define FLASHC_FSR_PROGE  (1u << 3)
#define FLASHC_KEY        0xA5000000u
#define FLASHC_CMD_WP     1u              /* write page */
#define FLASHC_CMD_EP     2u              /* erase page */
#define FLASHC_CMD_CPB    3u              /* clear page buffer */
#define FLASHC_PAGEN(p)   ((uint32_t)(p) << 8)
#define FLASH_PAGE_BYTES  512u            /* 128 words, 64 KB part */

/* ---- GPIO, 0xFFFF1000, 0x100 per port (17.6) ---- */
#define GPIO_BASE         0xFFFF1000u
#define GPIO_PORT(p)      (GPIO_BASE + 0x100u * (p))
#define GPIO_GPERS(p)     REG32(GPIO_PORT(p) + 0x04)
#define GPIO_GPERC(p)     REG32(GPIO_PORT(p) + 0x08)
#define GPIO_PMR0S(p)     REG32(GPIO_PORT(p) + 0x14)
#define GPIO_PMR0C(p)     REG32(GPIO_PORT(p) + 0x18)
#define GPIO_PMR1S(p)     REG32(GPIO_PORT(p) + 0x24)
#define GPIO_PMR1C(p)     REG32(GPIO_PORT(p) + 0x28)
#define GPIO_ODERS(p)     REG32(GPIO_PORT(p) + 0x44)
#define GPIO_ODERC(p)     REG32(GPIO_PORT(p) + 0x48)
#define GPIO_OVRS(p)      REG32(GPIO_PORT(p) + 0x54)
#define GPIO_OVRC(p)      REG32(GPIO_PORT(p) + 0x58)
#define GPIO_OVRT(p)      REG32(GPIO_PORT(p) + 0x5C)
#define GPIO_PVR(p)       REG32(GPIO_PORT(p) + 0x60)
#define GPIO_PUERS(p)     REG32(GPIO_PORT(p) + 0x74)
#define GPIO_PUERC(p)     REG32(GPIO_PORT(p) + 0x78)

/* ---- USBB, 0xFFFE0000 (22.8) ---- */
#define USBB_BASE         0xFFFE0000u
#define USB_UDCON         REG32(USBB_BASE + 0x0000)
#define USB_UDINT         REG32(USBB_BASE + 0x0004)
#define USB_UDINTCLR      REG32(USBB_BASE + 0x0008)
#define USB_UDINTE        REG32(USBB_BASE + 0x0010)
#define USB_UDINTECLR     REG32(USBB_BASE + 0x0014)
#define USB_UDINTESET     REG32(USBB_BASE + 0x0018)
#define USB_UERST         REG32(USBB_BASE + 0x001C)
#define USB_UECFG(n)      REG32(USBB_BASE + 0x0100 + 4u * (n))
#define USB_UESTA(n)      REG32(USBB_BASE + 0x0130 + 4u * (n))
#define USB_UESTACLR(n)   REG32(USBB_BASE + 0x0160 + 4u * (n))
#define USB_UECON(n)      REG32(USBB_BASE + 0x01C0 + 4u * (n))
#define USB_UECONSET(n)   REG32(USBB_BASE + 0x01F0 + 4u * (n))
#define USB_UECONCLR(n)   REG32(USBB_BASE + 0x0220 + 4u * (n))
#define USB_USBCON        REG32(USBB_BASE + 0x0800)
#define USB_USBSTA        REG32(USBB_BASE + 0x0804)
#define USB_USBSTACLR     REG32(USBB_BASE + 0x0808)
#define USB_FIFO8(n)      ((volatile uint8_t *)(USB_FIFO_BASE + 0x10000u * (n)))

/* UDCON */
#define UDCON_UADD_MASK   0x7Fu
#define UDCON_ADDEN       (1u << 7)
#define UDCON_DETACH      (1u << 8)
/* UDINT / UDINTCLR / UDINTESET */
#define UDINT_SUSP        (1u << 0)
#define UDINT_SOF         (1u << 2)
#define UDINT_EORST       (1u << 3)
#define UDINT_WAKEUP      (1u << 4)
#define UDINT_EP0INT      (1u << 12)
/* UERST */
#define UERST_EPEN(n)     (1u << (n))
#define UERST_EPRST(n)    (1u << (16 + (n)))
/* UECFGn */
#define UECFG_ALLOC       (1u << 1)
#define UECFG_EPBK_1      (0u << 2)
#define UECFG_EPBK_2      (1u << 2)
#define UECFG_EPSIZE_8    (0u << 4)
#define UECFG_EPSIZE_16   (1u << 4)
#define UECFG_EPSIZE_64   (3u << 4)
#define UECFG_EPDIR_IN    (1u << 8)
#define UECFG_EPTYPE_CTRL (0u << 11)
#define UECFG_EPTYPE_BULK (2u << 11)
#define UECFG_EPTYPE_INT  (3u << 11)
/* UESTAn */
#define UESTA_TXINI       (1u << 0)
#define UESTA_RXOUTI      (1u << 1)
#define UESTA_RXSTPI      (1u << 2)
#define UESTA_NAKOUTI     (1u << 3)
#define UESTA_NAKINI      (1u << 4)
#define UESTA_OVERFI      (1u << 5)
#define UESTA_STALLEDI    (1u << 6)
#define UESTA_RWALL       (1u << 16)
#define UESTA_CFGOK       (1u << 18)
#define UESTA_BYCT(v)     (((v) >> 20) & 0x7FFu)
/* UECONn / SET / CLR */
#define UECON_TXINE       (1u << 0)
#define UECON_RXOUTE      (1u << 1)
#define UECON_RXSTPE      (1u << 2)
#define UECON_FIFOCON     (1u << 14)
#define UECON_RSTDT       (1u << 18)
#define UECON_STALLRQ     (1u << 19)
/* USBCON */
#define USBCON_VBUSTE     (1u << 1)
#define USBCON_OTGPADE    (1u << 12)
#define USBCON_FRZCLK     (1u << 14)
#define USBCON_USBE       (1u << 15)
#define USBCON_UIDE       (1u << 24)
#define USBCON_UIMOD      (1u << 25)
/* USBSTA */
#define USBSTA_VBUS       (1u << 11)
#define USBSTA_CLKUSABLE  (1u << 14)  /* not in doc32059L; used by the stock
                                         firmware (Atmel ASF) after unfreezing */

/* ---- CPU helpers ---- */
#define cpu_irq_disable() __builtin_ssrf(SR_GM_BIT)
#define cpu_irq_enable()  __builtin_csrf(SR_GM_BIT)

static inline uint32_t cpu_count(void)
{
	return __builtin_mfsr(SYSREG_COUNT);
}

#endif
