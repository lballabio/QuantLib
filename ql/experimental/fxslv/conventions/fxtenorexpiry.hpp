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

/*! \file fxtenorexpiry.hpp
    \brief Expiry and delivery dates of FX option tenors.
*/

#ifndef quantlib_fx_tenor_expiry_hpp
#define quantlib_fx_tenor_expiry_hpp

#include <ql/experimental/fxslv/conventions/fxsettlementconvention.hpp>
#include <ql/time/period.hpp>
#include <vector>

namespace QuantLib {

    //! Delivery date of an FX option tenor traded on the given date
    /*! The value date of the tenor's expiry (see fxExpiryDate()): for
        tenors in days or weeks, of the trade date plus the tenor; for
        tenors in months or years, usually the spot date plus the tenor,
        Modified Following with the end-of-month rule (if the spot date is
        the last business day of its month, so is the delivery date), and
        earlier only if no expiry delivers on that date.  All dates are on
        the settlement calendar.
    */
    Date fxDeliveryDate(const Date& tradeDate,
                        const Period& tenor,
                        const FxSettleConvention& settlement);

    //! Expiry date of an FX option tenor traded on the given date
    /*! For tenors in days or weeks the trade date plus the tenor
        (Following; the next business day for days).  For tenors in months
        or years, the latest business day whose value date is not after the
        nominal delivery date, the spot date plus the tenor as above: this
        is the nominal delivery moved back by the spot lag, except across
        a holiday of the settlement calendar only (e.g. a USD holiday for
        EUR/USD, with the spot lag counted on TARGET), where it can be
        later, as two expiries then deliver on one date, or deliver
        earlier, as none may deliver on the nominal date (USD/ZAR traded
        on 25 March 2020: the 2M nominal delivery is Wednesday 27 May, but
        across Memorial Day Friday 22 May delivers on Tuesday 26 May and
        Tuesday 26 May on Thursday 28 May; the expiry is the Friday).
    */
    Date fxExpiryDate(const Date& tradeDate,
                      const Period& tenor,
                      const FxSettleConvention& settlement);

    //! Expiry dates of the given tenors, traded on the given date.
    std::vector<Date> fxExpiryDates(const Date& tradeDate,
                                    const std::vector<Period>& tenors,
                                    const FxSettleConvention& settlement);

}

#endif
