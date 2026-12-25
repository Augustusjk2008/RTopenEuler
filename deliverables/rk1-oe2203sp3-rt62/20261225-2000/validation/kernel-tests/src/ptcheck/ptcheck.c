// ptcheck: how the kernel's own page tables map the memory, and what may be written.
// 1. walks the linear map (all RAM) and counts the bytes mapped with 1 GiB / 2 MiB blocks, runs of 16 contiguous
//    entries and single 4 KiB pages; 2. asks the MMU (AT S1E1W) whether the kernel may write to: kernel code and constants,
//    this module's code and constants, and the same physical pages through the linear map. Nothing is written.
#include <linux/module.h>
#include <linux/mm.h>
#include <linux/memblock.h>
#include <asm/sysreg.h>
#include <asm/pgtable.h>
#include <asm/barrier.h>
static const int in_module_rodata[1024] = { 1, 2, 3 };
static int in_module_data = 5;
static bool writable(const void *p)
{
	unsigned long flags; u64 par;
	local_irq_save(flags);
	asm volatile("at s1e1w, %0" : : "r"(p)); isb(); par = read_sysreg(par_el1);
	local_irq_restore(flags);
	return !(par & 1);
}
static void *alias(const void *p) { return page_address(vmalloc_to_page(p)) + offset_in_page(p); }
static void show(const char *what, const void *p) { pr_info("write to %-34s %s\n", what, writable(p) ? "allowed" : "refused"); }
static u64 b1g, b2m, cont, p4k, ro;
static void walk(u64 a, u64 end)
{
	pgd_t *pgdir = phys_to_virt(read_sysreg(ttbr1_el1) & GENMASK_ULL(47, 12));
	while (a < end) {
		pgd_t *pgd = pgd_offset_pgd(pgdir, a); p4d_t *p4d = p4d_offset(pgd, a); pud_t *pud; pmd_t *pmd; pte_t *pte; u64 step;
		if (pgd_none(*pgd) || p4d_none(*p4d)) { a = pgd_addr_end(a, end); continue; }
		pud = pud_offset(p4d, a); step = pud_addr_end(a, end) - a;
		if (pud_none(*pud)) { a += step; continue; }
		if (pud_sect(*pud)) { b1g += step; if (pud_val(*pud) & PMD_SECT_RDONLY) ro += step; a += step; continue; }
		pmd = pmd_offset(pud, a); step = pmd_addr_end(a, end) - a;
		if (pmd_none(*pmd)) { a += step; continue; }
		if (pmd_sect(*pmd)) { b2m += step; if (pmd_val(*pmd) & PMD_SECT_RDONLY) ro += step; a += step; continue; }
		pte = pte_offset_kernel(pmd, a);
		if (pte_valid(*pte)) { if (pte_val(*pte) & PTE_CONT) cont += PAGE_SIZE; else p4k += PAGE_SIZE; if (pte_val(*pte) & PTE_RDONLY) ro += PAGE_SIZE; }
		a += PAGE_SIZE;
	}
}
static int __init ptcheck_init(void)
{
	const void *text = (void *)printk;
	u64 start = (u64)phys_to_virt(memstart_addr) & PAGE_MASK, end = (u64)high_memory;
	walk(start, end);
	pr_info("linear map %llu MiB: %llu MiB in 1 GiB blocks, %llu MiB in 2 MiB blocks, %llu KiB in 64 KiB runs, %llu KiB in 4 KiB pages; read-only %llu KiB\n",
		(b1g + b2m + cont + p4k) >> 20, b1g >> 20, b2m >> 20, cont >> 10, p4k >> 10, ro >> 10);
	show("kernel code", text); show("kernel code, linear map", lm_alias(text));
	show("module code", (void *)walk); show("module constants", in_module_rodata);
	show("module data", &in_module_data);
	show("module code, linear map", alias((void *)walk)); show("module constants, linear map", alias(in_module_rodata));
	return -EAGAIN;	/* nothing stays loaded */
}
module_init(ptcheck_init);
MODULE_LICENSE("GPL");
