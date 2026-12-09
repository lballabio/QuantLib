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

/*! \file fxsettlementconvention.hpp
    \brief Settle conventions for FX
*/

#ifndef quantlib_fx_settlement_convention_hpp
#define quantlib_fx_settlement_convention_hpp

#include <ql/errors.hpp>
#include <ql/time/calendar.hpp>
#include <utility>

namespace QuantLib {

    //! Settle conventions for FX pairs
    /*! An FX option needs two settle dates for its trade date and expiry:

        - the value date \f$ s_0 \f$ of the trade date \f$ t_0 \f$, on
          which the spot is quoted for settlement, and spot premium is
          exchanged;
        - the delivery date \f$ T_d \f$ of an option expiring on
          \f$ T_e \f$, which is the value date of the expiry date.

        Both are found by counting the spot lag in business days from the
        given date, with two calendars:

        - the days before the last are counted on the spot-lag calendar,
          that of the pair's two currencies other than USD: a USD holiday
          on T+1 does not move the spot date of a T+2 pair such as EUR/USD
          or USD/JPY;
        - the value date itself must be a business day of the settlement
          calendar, the joint calendar of the two currencies and, for a
          pair settling through USD, of the US, and of the spot-lag
          calendar: it is the first such day after the counted days.

        With a spot lag of 1, the one day counted is the value date, so a
        USD holiday on T+1 does move the spot date of a T+1 pair such as
        USD/CAD; with a lag of 0 the value date is the trade date, or the
        next good day.  Some currencies count USD holidays on T+1 too
        (e.g. some Latin American pairs, by local practice): give them a
        spot-lag calendar that includes the US.  With a single calendar
        both rules use it, as Calendar::advance() would.

        The settlement calendar is also the calendar of expiries and
        tenors (see fxExpiryDate()).
    */
    class FxSettleConvention {
      public:
        //! One calendar for counting the spot lag and for the value date.
        explicit FxSettleConvention(Calendar calendar, Natural spotLag = 2)
        : FxSettleConvention(calendar, calendar, spotLag) {}

        /*! \param spotLagCalendar the calendar the days before the value
                                   date are counted on: the pair's
                                   currencies other than USD.
            \param calendar        the calendar the value date must be a
                                   business day of: both currencies and,
                                   for pairs settling through USD, the US.
            \param spotLag         the spot lag in business days.
        */
        FxSettleConvention(Calendar spotLagCalendar, Calendar calendar, Natural spotLag)
        : spotLagCalendar_(std::move(spotLagCalendar)), calendar_(std::move(calendar)),
          spotLag_(spotLag) {
            QL_REQUIRE(!calendar_.empty(), "FX settlement convention requires a calendar");
            QL_REQUIRE(!spotLagCalendar_.empty(),
                       "FX settlement convention requires a spot-lag calendar");
        }

        //! The settlement calendar: of value dates, expiries and tenors.
        const Calendar& calendar() const { return calendar_; }
        //! The calendar the days before the value date are counted on.
        const Calendar& spotLagCalendar() const { return spotLagCalendar_; }
        Natural spotLag() const { return spotLag_; }

        //! Whether the date can be a value date: a business day of both calendars.
        bool isValueDate(const Date& d) const {
            return calendar_.isBusinessDay(d) && spotLagCalendar_.isBusinessDay(d);
        }

        //! Value/Settle date of the given trade date.
        Date valueDate(const Date& tradeDate) const {
            // value dates carry no time of day, even when the trade date does
            Date d(tradeDate.serialNumber());
            if (spotLag_ > 0) {
                for (Natural i = 1; i < spotLag_; ++i)
                    d = spotLagCalendar_.advance(d, 1, Days);
                ++d;
            }
            while (!isValueDate(d))
                ++d;
            return d;
        }

      private:
        Calendar spotLagCalendar_;
        Calendar calendar_;
        Natural spotLag_;
    };
}

#endif
