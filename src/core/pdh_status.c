/* pdh_status.c - the table behind pdh_status.h. */
#include "core/pdh_status.h"

#include <stddef.h>

/* C note: an array of structs initialised in place. `sizeof table / sizeof table[0]` is the
 * number of entries, worked out by the compiler, so adding a row needs no count update. */
static const struct {
    uint32_t code;
    const char *name;
    const char *meaning;
} table[] = {
    {WP_PDH_CSTATUS_VALID_DATA, "PDH_CSTATUS_VALID_DATA", "valid, unchanged since the last read"},
    {WP_PDH_CSTATUS_NEW_DATA, "PDH_CSTATUS_NEW_DATA", "valid"},
    {WP_PDH_CSTATUS_NO_MACHINE, "PDH_CSTATUS_NO_MACHINE", "the computer could not be reached"},
    {WP_PDH_CSTATUS_NO_INSTANCE, "PDH_CSTATUS_NO_INSTANCE", "the instance does not exist (yet)"},
    {WP_PDH_CSTATUS_ITEM_NOT_VALIDATED, "PDH_CSTATUS_ITEM_NOT_VALIDATED", "added but not yet read"},
    {WP_PDH_NO_DATA, "PDH_NO_DATA", "no data to return"},
    {WP_PDH_CALC_NEGATIVE_DENOMINATOR, "PDH_CALC_NEGATIVE_DENOMINATOR",
     "the rate's time base went backwards between the two samples"},
    {WP_PDH_CALC_NEGATIVE_TIMEBASE, "PDH_CALC_NEGATIVE_TIMEBASE", "the counter's time base went backwards"},
    {WP_PDH_CALC_NEGATIVE_VALUE, "PDH_CALC_NEGATIVE_VALUE", "the calculation gave a negative value"},
    {WP_PDH_CSTATUS_NO_OBJECT, "PDH_CSTATUS_NO_OBJECT", "the counter set does not exist"},
    {WP_PDH_CSTATUS_NO_COUNTER, "PDH_CSTATUS_NO_COUNTER", "the counter does not exist on this machine"},
    {WP_PDH_CSTATUS_INVALID_DATA, "PDH_CSTATUS_INVALID_DATA",
     "the raw value was lower than the previous one, or the system timer was off"},
    {WP_PDH_CSTATUS_NO_COUNTERNAME, "PDH_CSTATUS_NO_COUNTERNAME", "no counter path was given"},
    {WP_PDH_CSTATUS_BAD_COUNTERNAME, "PDH_CSTATUS_BAD_COUNTERNAME", "the counter path is malformed"},
};

static size_t find(uint32_t code)
{
    size_t i;
    for (i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].code == code) {
            return i;
        }
    }
    return SIZE_MAX;
}

const char *pdh_status_name(uint32_t code)
{
    size_t i = find(code);
    return i == SIZE_MAX ? NULL : table[i].name;
}

const char *pdh_status_meaning(uint32_t code)
{
    size_t i = find(code);
    return i == SIZE_MAX ? NULL : table[i].meaning;
}
