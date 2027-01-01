/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2025 Raghav Subbarao

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/experimental/fxslv/fxvanillagreeks.hpp>
#include <initializer_list>

namespace QuantLib {

    namespace {

        // the one change whose name starts with the given kind, e.g. "spot" or "ATM"
        Size indexOfKind(const std::vector<std::string>& names, const std::string& kind) {
            Size found = Null<Size>();
            for (Size i = 0; i < names.size(); ++i) {
                if (names[i].compare(0, kind.size(), kind) == 0) {
                    QL_REQUIRE(found == Null<Size>(), "two " << kind << " changes: "
                                                             << names[found] << ", " << names[i]);
                    found = i;
                }
            }
            return found;
        }

        Size indexOf(const std::vector<std::string>& names, const std::string& name) {
            for (Size i = 0; i < names.size(); ++i)
                if (names[i] == name)
                    return i;
            return Null<Size>();
        }

    }

    std::vector<std::pair<Size, Size>> fxVanillaCrossTerms(const std::vector<std::string>& names) {
        const Size spot = indexOfKind(names, "spot"), atm = indexOfKind(names, "ATM");
        if (spot == Null<Size>() || atm == Null<Size>())
            return {};
        return {{spot, atm}, {atm, spot}};
    }

    FxVanillaGreeks fxVanillaGreeks(const FxSensitivities& s,
                                    const FxPairMarket& market,
                                    const Date& expiry,
                                    Real rrScale,
                                    Real bfScale) {
        const Real none = Null<Real>();
        const Size spot = indexOfKind(s.names, "spot"), atm = indexOfKind(s.names, "ATM"),
                   rr = indexOfKind(s.names, "risk reversals"),
                   bf = indexOfKind(s.names, "butterflies"),
                   roll = indexOf(s.names, "roll"), decay = indexOf(s.names, "decay"),
                   rollDown = indexOf(s.names, "roll-down");
        auto first = [&](Size i) { return i == Null<Size>() ? none : s.first[i]; };
        auto second = [&](Size i, Size j) {
            return i == Null<Size>() || j == Null<Size>() ? none : s.second[i][j];
        };
        // a product, or a sum, of greeks some of which may be missing
        auto known = [&](std::initializer_list<Real> xs) {
            for (Real x : xs)
                if (x == none)
                    return false;
            return true;
        };
        auto scaled = [&](Real x, Real factor) { return x == none ? none : x * factor; };

        const Real S = market.spot();
        const Real Bf = market.blackProcess()->dividendYield()->discount(expiry);

        FxVanillaGreeks r;
        r.npv = s.value;
        r.spotDelta = scaled(first(spot), 1.0 / S);
        r.fwdDelta = scaled(r.spotDelta, 1.0 / Bf);
        r.spotGamma = scaled(second(spot, spot), 0.01 / S);
        r.fwdGamma = scaled(r.spotGamma, 1.0 / Bf);
        r.thetaDecay = first(decay);
        r.thetaRollDown = first(rollDown);
        r.theta = roll != Null<Size>() ? first(roll) :
                  known({r.thetaDecay, r.thetaRollDown}) ? r.thetaDecay + r.thetaRollDown :
                                                           none;
        r.vega = scaled(first(atm), 0.01);
        r.rega = scaled(first(rr), rrScale);
        r.sega = scaled(first(bf), bfScale);
        r.vanna = scaled(second(spot, atm), 0.01 / S);
        r.navva = scaled(second(atm, spot), 1.0e-4);
        r.volga = scaled(second(atm, atm), 1.0e-4);

        // the hedge of the value in foreign currency, V/S: delta - V/S, and
        // its derivatives in spot and vol
        FxPremiumAdjustedGreeks& pa = r.premiumAdjusted;
        pa.spotDelta = known({r.spotDelta}) ? r.spotDelta - r.npv / S : none;
        pa.fwdDelta = scaled(pa.spotDelta, 1.0 / Bf);
        pa.spotGamma = known({r.spotGamma, r.spotDelta}) ?
                           r.spotGamma - 0.01 * r.spotDelta + 0.01 * r.npv / S :
                           none;
        pa.fwdGamma = scaled(pa.spotGamma, 1.0 / Bf);
        pa.vanna = known({r.vanna, r.vega}) ? r.vanna - r.vega / S : none;
        return r;
    }

}
