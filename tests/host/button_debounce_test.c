#include <assert.h>
#include "button_debounce.h"

int main(void)
{
    OwlButtonDebounce f1 = {0}, f2 = {0};
    assert(!OwlButtonUpdate(&f1, 1));
    assert(!OwlButtonUpdate(&f1, 0));
    assert(!OwlButtonUpdate(&f1, 1));
    assert(!OwlButtonUpdate(&f1, 1));
    assert(OwlButtonUpdate(&f1, 1));
    assert(f1.stable == 1 && f2.stable == 0);
    assert(!OwlButtonUpdate(&f1, 1));
    assert(!OwlButtonUpdate(&f1, 0));
    assert(!OwlButtonUpdate(&f1, 0));
    assert(OwlButtonUpdate(&f1, 0));
    assert(f1.stable == 0);
    assert(!OwlButtonUpdate(&f2, 1));
    assert(!OwlButtonUpdate(&f2, 1));
    assert(OwlButtonUpdate(&f2, 1));
    assert(f2.stable == 1 && f1.stable == 0);
    return 0;
}
