/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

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

#include <ql/errors.hpp>
#include <ql/experimental/fxslv/conventions/fxtenorexpiry.hpp>

namespace QuantLib {

    namespace {

        bool isShortTenor(const Period& tenor) {
            return tenor.units() == Days || tenor.units() == Weeks;
        }

        Date shortTenorExpiry(const Date& tradeDate,
                              const Period& tenor,
                              const FxSettleConvention& settlement) {
            const Calendar& cal = settlement.calendar();
            // overnight is the next business day, whatever falls in between
            if (tenor.units() == Days)
                return cal.advance(tradeDate, tenor.length(), Days);
            return cal.adjust(tradeDate + tenor, Following);
        }

        // the spot date plus the tenor, before any expiry is found for it
        Date nominalDelivery(const Date& tradeDate,
                             const Period& tenor,
                             const FxSettleConvention& settlement) {
            const Date spotDate = settlement.valueDate(tradeDate);
            return settlement.calendar().advance(spotDate, tenor, ModifiedFollowing, true);
        }

    }

    Date fxDeliveryDate(const Date& tradeDate,
                        const Period& tenor,
                        const FxSettleConvention& settlement) {
        return settlement.valueDate(fxExpiryDate(tradeDate, tenor, settlement));
    }

    Date fxExpiryDate(const Date& tradeDate,
                      const Period& tenor,
                      const FxSettleConvention& settlement) {
        QL_REQUIRE(tenor.length() > 0, "positive tenor required, " << tenor << " given");
        if (isShortTenor(tenor))
            return shortTenorExpiry(tradeDate, tenor, settlement);
        const Date nominal = nominalDelivery(tradeDate, tenor, settlement);
        // the nominal delivery back by the spot lag, then the latest business
        // day delivering on it or before: with a spot-lag calendar apart from
        // the settlement calendar two expiries can deliver on one date, or
        // none on the nominal one (USD holidays between them for a USD pair)
        const Calendar& cal = settlement.calendar();
        Date expiry = cal.advance(nominal, -static_cast<Integer>(settlement.spotLag()), Days);
        while (settlement.valueDate(expiry) > nominal)
            expiry = cal.advance(expiry, -1, Days);
        for (Date next = cal.advance(expiry, 1, Days); settlement.valueDate(next) <= nominal;
             next = cal.advance(next, 1, Days))
            expiry = next;
        QL_ENSURE(expiry > tradeDate,
                  "tenor " << tenor << " traded on " << tradeDate << " expires on " << expiry);
        return expiry;
    }

    std::vector<Date> fxExpiryDates(const Date& tradeDate,
                                    const std::vector<Period>& tenors,
                                    const FxSettleConvention& settlement) {
        std::vector<Date> expiries;
        expiries.reserve(tenors.size());
        for (const auto& tenor : tenors)
            expiries.push_back(fxExpiryDate(tradeDate, tenor, settlement));
        return expiries;
    }

}
