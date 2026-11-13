#include <assert.h>

#include "tlb.h"

/* TODO bodies are placeholders: lookup returns false without changing its
 * output, and void functions do nothing. Implement the contracts in tlb.h.
 */

void sf_tlb_flush(sf_tlb_t *tlb)
{
    // TODO: Invalidate every TLB entry.
    for(int i = 0; i < SF_TLB_ENTRIES; i++){
        tlb->entries[i].valid = false;
    }
}

bool sf_tlb_lookup(const sf_tlb_t *tlb, sf_va_t va, sf_tlb_entry_t *out_entry)
{
    // TODO: Check the indexed slot's validity and virtual-page tag.
    // On a hit, copy the entry and return true; on a miss, preserve the output.
    size_t index = sf_tlb_index(va);
    sf_tlb_entry_t lookup = tlb->entries[index];
    uint64_t vpn = sf_tlb_vpn(va);
    if(lookup.valid == false || lookup.vpn != vpn){
        return false;
    }
    *out_entry = lookup;
    return true;
}

void sf_tlb_insert(sf_tlb_t *tlb, sf_va_t va, sf_frame_t frame,
                   uint64_t permissions)
{
    // TODO: Cache the page's frame and permissions, replacing its indexed slot.
    uint64_t vpn = sf_tlb_vpn(va);
    size_t index = sf_tlb_index(va);

    tlb->entries[index].vpn = vpn;
    tlb->entries[index].frame = frame;
    tlb->entries[index].permissions = permissions;
    tlb->entries[index].valid = true;
}

void sf_tlb_invalidate(sf_tlb_t *tlb, sf_va_t va)
{
    // TODO: Invalidate the indexed entry only if its tag matches this page.
    size_t index = sf_tlb_index(va);
    uint64_t vpn = sf_tlb_vpn(va);

    if(tlb->entries[index].valid == false || tlb->entries[index].vpn != vpn){
        return;
    }
    tlb->entries[index].valid = false;
}
