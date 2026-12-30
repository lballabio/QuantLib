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

#include <ql/time/calendars/colombia.hpp>

namespace QuantLib {

    Colombia::Colombia(Market) {
        // all calendar instances share the same implementation instance
        static ext::shared_ptr<Calendar::Impl> impl(new Colombia::CseImpl);
        impl_ = impl;
    }

    bool Colombia::CseImpl::isBusinessDay(const Date& date) const {
        Weekday w = date.weekday();
        Day d = date.dayOfMonth(), dd = date.dayOfYear();
        Month m = date.month();
        Year y = date.year();
        Day em = easterMonday(y);
        if (isWeekend(w)
            // New Year's Day
            || ((d == 1 || (d == 2 && w == Monday)) && m == January)
            // Epiphany
            || (d >= 6 && d <= 12 && w == Monday && m == January)
            // St. Joseph's Day
            || (d >= 19 && d <= 25 && w == Monday && m == March)
            // Maundy Thursday
            || (dd == em - 4)
            // Good Friday
            || (dd == em - 3)
            // Labour Day
            || (d == 1 && m == May)
            // Ascension Day
            || (dd == em + 42)
            // Corpus Christi
            || (dd == em + 63)
            // Sacred Heart
            || (dd == em + 70)
            // Saint Peter and Saint Paul
            || (((d >= 29 && m == June) || (d <= 5 && m == July)) && w == Monday)
            // Our Lady of the Rosary of Chiquinquirá (from 2026)
            || (y >= 2026 && m == July && d >= 9 && d <= 15 && w == Monday)
            // Declaration of Independence
            || (d == 20 && m == July)
            // Battle of Boyacá
            || (d == 7 && m == August)
            // Assumption
            || (d >= 15 && d <= 21 && w == Monday && m == August)
            // Columbus Day
            || (d >= 12 && d <= 18 && w == Monday && m == October)
            // All Saints' Day
            || (d >= 1 && d <= 7 && w == Monday && m == November)
            // Independence of Cartagena
            || (d >= 11 && d <= 17 && w == Monday && m == November)
            // Immaculate Conception
            || (d == 8 && m == December)
            // Christmas
            || (d == 25 && m == December)
            // New Year's Eve, a non-trading day of the exchange since 2024
            || (d == 31 && m == December && y >= 2024))
            return false; // NOLINT(readability-simplify-boolean-expr)
        return true;
    }

}
