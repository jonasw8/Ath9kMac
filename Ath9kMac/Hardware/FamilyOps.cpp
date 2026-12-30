#include "FamilyOps.hpp"

namespace Ath9k {

const FamilyOps &familyOps(Family family)
{
    switch (family) {
    case Family::AR5008: return ar5008Ops();
    case Family::AR9002: return ar9002Ops();
    case Family::AR9003: return ar9003Ops();
    case Family::AR9004: return ar9004Ops();
    }
    return ar5008Ops(); // Unknown values remain non-operational.
}

} // namespace Ath9k
