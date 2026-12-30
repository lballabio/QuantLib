/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Francois Botha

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

#include <ql/time/calendars/cyprus.hpp>
#include <ql/errors.hpp>

namespace QuantLib {

    Cyprus::Cyprus(Market market) {
        // all calendar instances for the same market share the same implementation instance
        static auto publicImpl = ext::make_shared<Cyprus::PublicImpl>();
        static auto cseImpl = ext::make_shared<Cyprus::CSEImpl>();
        switch (market) {
          case Public:
            impl_ = publicImpl;
            break;
          case CSE:
            impl_ = cseImpl;
            break;
          default:
            QL_FAIL("unknown market");
        }
    }

    bool Cyprus::PublicImpl::isBusinessDay(const Date& date) const {
        Weekday w = date.weekday();
        Day d = date.dayOfMonth(), dd = date.dayOfYear();
        Month m = date.month();
        Year y = date.year();
        Day em = easterMonday(y);
        if (isWeekend(w)
            // New Year's Day
            || (d == 1 && m == January)
            // Epiphany
            || (d == 6 && m == January)
            // Greek Independence Day
            || (d == 25 && m == March)
            // Cyprus National Day
            || (d == 1 && m == April)
            // Clean Monday
            || (dd == em - 49)
            // Orthodox Good Friday
            || (dd == em - 3)
            // Orthodox Easter Monday
            || (dd == em)
            // Orthodox Easter Tuesday
            || (dd == em + 1)
            // Labour Day
            || (d == 1 && m == May)
            // Holy Spirit Day
            || (dd == em + 49)
            // Assumption
            || (d == 15 && m == August)
            // Cyprus Independence Day
            || (d == 1 && m == October)
            // Greek National Day
            || (d == 28 && m == October)
            // Christmas Eve
            || (d == 24 && m == December)
            // Christmas
            || (d == 25 && m == December)
            // Boxing Day
            || (d == 26 && m == December))
            return false; // NOLINT(readability-simplify-boolean-expr)
        return true;
    }

    bool Cyprus::CSEImpl::isBusinessDay(const Date& date) const {
        static const PublicImpl publicCalendar;
        if (!publicCalendar.isBusinessDay(date))
            return false;

        Day dd = date.dayOfYear();
        Year y = date.year();
        Day em = easterMonday(y);
        if (// Catholic Good Friday
            (dd == em - 3)
            // Catholic Easter Monday
            || (dd == em))
            return false; // NOLINT(readability-simplify-boolean-expr)
        return true;
    }

}
