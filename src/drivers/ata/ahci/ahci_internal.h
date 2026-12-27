#ifndef _ATA_AHCI_INTERNAL_H
#define _ATA_AHCI_INTERNAL_H

#include <arch-config.h>
#include <def/bits.h>
#include <device/pci.h>
#include <io/region.h>
#include <kernel/interrupt.h>
#include <kernel/wait.h>
#include <mm/page.h>
#include <sync/spinlock.h>

#include "../internal.h"

/* HBA Generic Host Control registers (relative to ABAR / BAR5) */
#define HBA_CAP            0x00
#define HBA_GHC            0x04
#define HBA_IS             0x08
#define HBA_PI             0x0C
#define HBA_VS             0x10

#define HBA_GHC_HR         BIT(0)
#define HBA_GHC_IE         BIT(1)
#define HBA_GHC_AE         BIT(31)

/* Port registers (relative to ABAR + 0x100 + port * 0x80) */
#define AHCI_PORT_BASE(p)  (0x100U + ((uint32_t)(p) * 0x80U))
#define AHCI_PORT_SIZE     0x80U

#define PX_CLB             0x00
#define PX_CLBU            0x04
#define PX_FB              0x08
#define PX_FBU             0x0C
#define PX_IS              0x10
#define PX_IE              0x14
#define PX_CMD             0x18
#define PX_TFD             0x20
#define PX_SIG             0x24
#define PX_SSTS            0x28
#define PX_SERR            0x30
#define PX_SACT            0x34
#define PX_CI              0x38

#define PX_CMD_ST          BIT(0)
#define PX_CMD_FRE         BIT(4)
#define PX_CMD_FR          BIT(14)
#define PX_CMD_CR          BIT(15)

#define PX_IS_DHRS         BIT(0)
#define PX_IS_PSS          BIT(1)
#define PX_IS_DSS          BIT(2)
#define PX_IS_SDBS         BIT(3)
#define PX_IS_UFS          BIT(4)
#define PX_IS_DPS          BIT(5)
#define PX_IS_PCS          BIT(6)
#define PX_IS_PRCS         BIT(22)
#define PX_IS_IPMS         BIT(23)
#define PX_IS_OFS          BIT(24)
#define PX_IS_INFS         BIT(26)
#define PX_IS_IFS          BIT(27)
#define PX_IS_HBDS         BIT(28)
#define PX_IS_HBFS         BIT(29)
#define PX_IS_TFES         BIT(30)

#define PX_IS_ERR_MASK     (PX_IS_TFES | PX_IS_HBFS | PX_IS_HBDS | \
			    PX_IS_IFS | PX_IS_INFS | PX_IS_OFS)

#define PX_IE_DEFAULT      (PX_IS_DHRS | PX_IS_PSS | PX_IS_DSS | \
			    PX_IS_SDBS | PX_IS_DPS | PX_IS_ERR_MASK)

#define SATA_SIG_ATA       0x00000101U
#define SATA_SIG_ATAPI     0xEB140101U

#define AHCI_MAX_PORTS     32
#define AHCI_MAX_SLOTS     32
#define AHCI_MAX_PRDT      24
#define AHCI_TIMEOUT_MS    5000U

/* Command Header flags */
#define AHCI_CMD_CFL_MASK  0x1F
#define AHCI_CMD_WRITE     BIT(6)

/* FIS types */
#define FIS_TYPE_REG_H2D   0x27

struct ahci_cmd_header {
	uint16_t flags;        /* CFL[4:0], A[5], W[6], P[7], R[8], B[9], C[10], PMP[15:12] */
	uint16_t prdtl;        /* PRDT entries count */
	volatile uint32_t prdbc; /* Physical Region Descriptor Byte Count transferred */
	uint32_t ctba;         /* Command Table Descriptor Base Address */
	uint32_t ctbau;        /* Upper 32 bits */
	uint32_t rsv[4];
} __packed;

struct ahci_prdt_entry {
	uint32_t dba;          /* Data Base Address */
	uint32_t dbau;         /* Upper 32 bits */
	uint32_t rsv0;
	uint32_t dbc;          /* Byte count - 1 in bits [21:0], Interrupt on Completion in bit 31 */
} __packed;

struct ahci_cmd_table {
	uint8_t cfis[64];
	uint8_t acmd[16];
	uint8_t rsv[48];
	struct ahci_prdt_entry prdt[AHCI_MAX_PRDT]; /* 128 + 24 * 16 = 512 bytes */
} __packed;

struct ahci_fis_h2d {
	uint8_t fis_type;      /* FIS_TYPE_REG_H2D */
	uint8_t pmport_c;      /* pmport[3:0], rsv[6:4], c[7] (1=command) */
	uint8_t command;
	uint8_t featurel;

	uint8_t lba0;
	uint8_t lba1;
	uint8_t lba2;
	uint8_t device;

	uint8_t lba3;
	uint8_t lba4;
	uint8_t lba5;
	uint8_t featureh;

	uint8_t countl;
	uint8_t counth;
	uint8_t icc;
	uint8_t control;

	uint8_t rsv[4];
} __packed;

struct ahci_hba;

struct ahci_slot {
	struct wait_queue_head waitq;
	volatile bool done;
	int error;
};

struct ahci_port {
	struct ata_device ata;
	struct ahci_hba *hba;
	uint8_t port_num;
	bool present;

	io_region_t regs;

	/* DMA allocations */
	struct page *dma_page;      /* 4 KiB: CLB (1 KiB) + RX FIS (256 B) + ID scratch (512 B) */
	struct page *cmd_tbl_pages; /* 16 KiB: 32 x 512 B Command Tables */

	struct ahci_cmd_header *cmd_list;
	void *rx_fis;
	uint16_t *id_scratch;
	paddr_t id_scratch_phys;
	struct ahci_cmd_table *cmd_tables;
	paddr_t cmd_tables_phys;

	spinlock_t lock;
	uint32_t slot_bitmap;
	uint32_t active_mask;
	struct wait_queue_head slot_waitq;
	struct ahci_slot slots[AHCI_MAX_SLOTS];
};

struct ahci_hba {
	struct pci_device *pdev;
	io_region_t regs;
	vaddr_t abar_map_base;
	uint32_t cap;
	uint32_t pi;
	uint8_t nr_slots;
	uint8_t irq;
	bool irq_registered;
	struct ahci_port *ports[AHCI_MAX_PORTS];
};

extern const struct ata_transport_ops ahci_transport_ops;

int ahci_port_probe(struct ahci_hba *hba, uint8_t port_num, struct ahci_port **out_port);
void ahci_port_release(struct ahci_port *port);
void ahci_port_irq(struct ahci_port *port);

#endif
