#include <kernel/sched.h>
#include <kernel/stacktrace.h>
#include <kernel/kallsyms.h>
#include <mm/page.h>
#include <mm/kmap.h>
#include <mm/vma.h>
#include <def/errno.h>
#include <lib/string.h>
#include <lib/assert.h>
#include <asm/idt.h>

#include <asm-generic/extable.h>

#define PAGE_ALIGN_DOWN(addr) ((addr) & ~(PAGE_SIZE - 1))

extern void page_fault_entry();

typedef struct {
	unsigned long addr;
	unsigned long err;
	int8_t present, write, user, rsvd, exec;
} pf_info_t;

static inline pf_info_t pf_decode(unsigned long err, unsigned long cr2){
	pf_info_t pf;

	pf.addr = cr2;
	pf.err = err;
	pf.present = err >> 0 & 1;
	pf.write   = err >> 1 & 1;
	pf.user    = err >> 2 & 1;
	pf.rsvd    = err >> 3 & 1;
	pf.exec    = err >> 4 & 1;

	return pf;
}

static inline unsigned long cr2(){
	unsigned long cr2;
	__asm__ volatile("mov %%cr2, %0" : "=r" (cr2));
	return cr2;
}

void dump_regs(struct registers* regs){
	printk(
		"eax %#010lX ebx %#010lX ecx %#010lX edx %#010lX\n",
		regs->ax, regs->bx, regs->cx, regs->dx
	);

	printk( 
		"esi %#010lX edi %#010lX esp %#010lX ebp %#010lX\n",
		regs->si, regs->di, regs->sp, regs->bp
	);

	printk(
		"ds %#010lX es %#010lX fs %#010lX gs %#010lX\n",
		regs->ds, regs->es, regs->fs, regs->gs
	);

	const char* name = NULL;
	uintptr_t offset = 0;
	kallsyms_lookup_symbol(regs->ip, &name, &offset);

	printk(
		"ip %#010lX (%s+%#lx) cs %#010lX ss %#010lX\n",
		regs->ip, name ? name : "???", offset, regs->cs, regs->ss
	);

	printk(
		"eflags %#010lX kesp %#010lX\n",
		regs->flags, regs->ksp
	);

	printk(
		"int %#010lX err %#010lX\n",
		regs->int_no, regs->err_code
	);
}

static inline void show_pf_info(pf_info_t* pf){
	printk(
		"\nPage fault at %#010lx (ec=%#010lx) [present=%d, write=%d, user=%d, rsvd=%d, exec=%d]\n", 
		pf->addr, pf->err, pf->present, pf->write, pf->user, pf->rsvd, pf->exec
	);
}

// Missing page fault on shared region: map the page DO CACHE (without copying)
static int vm_handle_shared(struct vm_region* region, uintptr_t addr, int write)
{
	struct paging_ctx *ctx = current->mm->ctx;
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);
	struct inode *inode = region->file->inode;
	off_t off = region->file_offset + (off_t)(page_addr - region->start);

	if (off < 0 || (size_t)off >= inode->size){
		return force_sig(current, SIGBUS);
	}

	struct page *page = pagecache_get_page(inode->i_mapping, (pgoff_t)(off / PAGE_SIZE), true);
	if (IS_ERR(page))
		return PTR_ERR(page);

	mem_flags_t flags = region->mem_flags;
	if (write)
		set_page_dirty(page);
	else
		flags &= ~MEM_WRITE; // map read-only to trap the 1st write (dirty)

	int res = mmu_mmap(ctx, page_to_phys(page), page_addr, PAGE_SIZE, flags);
	if (IS_ERR_VALUE(res)) {
		page_put(page);
		return res;
	}

	mmu_invlpg(ctx, page_addr);
	return SUCCESS; // pagecache_get_page ref is passed to PTE
}

// write on present and read-only shared region: dirty and release the writing (NEVER copy)
static int vm_handle_shared_wp(struct vm_region* region, uintptr_t addr)
{
	struct paging_ctx *ctx = current->mm->ctx;
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);

	struct page *page = phys_to_page(mmu_translate(ctx, page_addr));
	if (!page)
		return -ENOENT;

	set_page_dirty(page);
	mmu_set_flags(ctx, page_addr, region->mem_flags);
	mmu_invlpg(ctx, page_addr);
	return SUCCESS;
}

static int vm_handle_file(struct vm_region* region, uintptr_t addr) {
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);
	off_t file_offset = region->file_offset + (page_addr - region->start);

	struct page* page = page_alloc(0, 0x0);
	if (!page) return -ENOMEM;

	if (region->file) {
		void* kernel_virt = kmap(page);
		if (!kernel_virt) {
			page_free(page);
			return -ENOMEM;
		}

		memset(kernel_virt, 0x0, PAGE_SIZE);

		size_t page_offset = page_addr - region->start;
		if (page_offset < region->file_size) {
			size_t to_read = region->file_size - page_offset;
			if (to_read > PAGE_SIZE)
				to_read = PAGE_SIZE;

			int n = vfs_pread(region->file, kernel_virt, to_read, file_offset);
			if (n < 0) {
				kunmap(page);
				page_free(page);
				return n;
			}
		}

		kunmap(page);
	}

	int res = mmu_mmap(current->mm->ctx, page_to_phys(page), page_addr, PAGE_SIZE, region->mem_flags);
	if (IS_ERR_VALUE(res)) {
		page_free(page);
		return res;
	}

	mmu_invlpg(current->mm->ctx, page_addr);
	return SUCCESS;
}

static int vm_handle_anon(struct vm_region* region, uintptr_t addr) {
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);

	struct page* page = page_alloc(0, 0x0);
	if (!page) return -ENOMEM;

	void* kernel_virt = kmap(page);
	if (!kernel_virt) {
		page_free(page);
		return -ENOMEM;
	}

	memset(kernel_virt, 0x0, PAGE_SIZE);
	kunmap(page);

	int res = mmu_mmap(current->mm->ctx, page_to_phys(page), page_addr, PAGE_SIZE, region->mem_flags);
	if (IS_ERR_VALUE(res)) {
		page_free(page);
		return res;
	}

	mmu_invlpg(current->mm->ctx, page_addr);
	return SUCCESS;
}

static int vm_handle_stack(struct vm_region* region, uintptr_t addr) {
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);
	
	struct page* page = page_alloc(0, 0x0);
	if (!page) return -ENOMEM;

	void* kernel_virt = kmap(page);
	if (!kernel_virt) {
		page_free(page);
		return -ENOMEM;
	}

	memset(kernel_virt, 0x0, PAGE_SIZE);
	kunmap(page);

	int res = mmu_mmap(current->mm->ctx, page_to_phys(page), page_addr, PAGE_SIZE, region->mem_flags);
	if (IS_ERR_VALUE(res)) {
		page_free(page);
		return res;
	}

	mmu_invlpg(current->mm->ctx, page_addr);
	return SUCCESS;
}

static int vm_handle_cow(struct vm_region* region, uintptr_t addr) {
	uintptr_t page_addr = PAGE_ALIGN_DOWN(addr);
	int res = SUCCESS;

	if (page_addr < region->start || page_addr >= region->end) {
		return -EFAULT;
	}

	uintptr_t phys = mmu_translate(current->mm->ctx, page_addr);
	struct page* page = phys_to_page(phys);
	if (!page) return -ENOENT;

	if (atomic_read(&page->refcount) == 1) {
		mmu_set_flags(current->mm->ctx, page_addr, region->mem_flags);
		mmu_invlpg(current->mm->ctx, page_addr);
		return SUCCESS;
	}

	struct page* new_page = page_alloc(0, 0x0);
	if (!new_page) return -ENOMEM;

	void* new_virt = kmap(new_page);
	if (!new_virt) {
		res = -ENOMEM;
		goto err_free_new;
	}

	void* old_virt = kmap(page);
	if (!old_virt) {
		res = -ENOMEM;
		goto err_unmap_new;
	}

	memcpy(new_virt, old_virt, PAGE_SIZE);

	kunmap(page);
	kunmap(new_page);

	res = mmu_mmap(current->mm->ctx, page_to_phys(new_page), page_addr, PAGE_SIZE, region->mem_flags);
	if (IS_ERR_VALUE(res)) {
		goto err_free_new;
	}

	mmu_invlpg(current->mm->ctx, page_addr);
	page_put(page);

	return SUCCESS;

err_unmap_new:
	kunmap(new_page);
err_free_new:
	page_free(new_page);
	return res;
}

static int fixup_page_fault(pf_info_t* pf){
	int handle_res = -EFAULT;
	struct vm_region* region = vma_lookup(current->mm, pf->addr);

	if(!region){
		return -EFAULT;
	}

	if (pf->write && !(region->mem_flags & MEM_WRITE))
		return -EFAULT;

	if (!pf->write && !(region->mem_flags & MEM_READ))
		return -EFAULT;

	if (pf->exec && !(region->mem_flags & MEM_EXEC))
		return -EFAULT;

	const int shared = region->file && (region->mem_flags & MEM_SHARED);

	if(pf->present){
		if(pf->write && (region->mem_flags & MEM_WRITE)){
			handle_res = shared ? vm_handle_shared_wp(region, pf->addr)
								: vm_handle_cow(region, pf->addr);
			goto check_res;
		}
		return -EFAULT;
	}

	if(shared)
		handle_res = vm_handle_shared(region, pf->addr, pf->write);
	else if(region->mem_flags & MEM_GROWSDOWN)
		handle_res = vm_handle_stack(region, pf->addr);
	else if(region->file)
		handle_res = vm_handle_file(region, pf->addr);
	else
		handle_res = vm_handle_anon(region, pf->addr);

check_res:
	return handle_res;
}

void page_fault_handler(struct registers* regs){
	pf_info_t pf = pf_decode(regs->err_code, cr2());
	int res;

	if(!current || !pf.user){
		struct exception_entry* e = find_extable(regs->ip);
		if (e){
			if(fixup_page_fault(&pf) < 0){
				regs->ip = e->fixup;
			}

			return;
		}

		show_pf_info(&pf);
		dump_regs(regs);
		dump_stack(regs);
		panic("Kernel page fault!");
	}

	res = fixup_page_fault(&pf);

	switch(res){
		case -EFAULT:
		case -ENOENT:
			force_sig(current, SIGSEGV);
			break;
		case -ENOMEM:
			pr_err("Out of memory on process \"%s\" (%d)! Killing!\n", current->name, current->pid);
			force_sig(current, SIGKILL);
			break;
		case SUCCESS:
			break;
		default:
			pr_err("Unexpected error on page fault: %d\n", res);
			force_sig(current, SIGILL);
			break;
	}

	if(regs_is_user_mode(regs)){
		do_signal(regs);
	}
}

void __init fault_init(){
	idt_set_gate(
		0xE,
		(uint32_t)page_fault_entry,
		GDT_KERNEL_CODE,
		(IDT_PRESENT | IDT_DPL0 | IDT_TYPE_INT_GATE32)
	);
}
