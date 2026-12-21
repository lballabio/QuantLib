/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2005 StatPro Italia srl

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

#include <ql/time/calendars/argentina.hpp>

namespace QuantLib {

    Argentina::Argentina(Market) {
        // all calendar instances share the same implementation instance
        static auto impl = ext::make_shared<Argentina::MervalImpl>();
        impl_ = impl;
    }

    bool Argentina::MervalImpl::isBusinessDay(const Date& date) const {
        Weekday w = date.weekday();
        Day d = date.dayOfMonth(), dd = date.dayOfYear();
        Month m = date.month();
        Year y = date.year();
        Day em = easterMonday(y);
        if (isWeekend(w)
            // New Year's Day
            || (d == 1 && m == January)
            // Carnival Monday and Tuesday
            || ((dd == em-49 || dd == em-48) && y >= 2010)
            // Day of Remembrance for Truth and Justice
            || (d == 24 && m == March && y >= 2008)
            // Malvinas Day (moved to March 31st in 2020)
            || (d == 2 && m == April && y >= 2007 && y != 2020)
            || (d == 31 && m == March && y == 2020)
            // Holy Thursday
            || (dd == em-4)
            // Good Friday
            || (dd == em-3)
            // Labour Day
            || (d == 1 && m == May)
            // May Revolution
            || (d == 25 && m == May)
            // Death of General Manuel Belgrano
            || (d >= 15 && d <= 21 && w == Monday && m == June && y < 2012)
            || (d == 20 && m == June && y >= 2012)
            // Death of General Martín Miguel de Güemes, June 17th, moved to
            // Monday if on a Tuesday, Wednesday or Thursday
            || (((d >= 15 && d <= 17 && w == Monday) || (d == 21 && w == Monday)
                 || (d == 17 && w == Friday)) && m == June && y >= 2016)
            // Bridge day
            || (d == 19 && m == June && y == 2023)
            // Independence Day
            || (d == 9 && m == July)
            // Death of General José de San Martín
            || (d >= 15 && d <= 21 && w == Monday && m == August)
            // Columbus Day
            || ((d == 10 || d == 11 || d == 12 || d == 15 || d == 16)
                && w == Monday && m == October)
            // National Sovereignty Day
            || (d >= 22 && d <= 28 && w == Monday && m == November
                && y >= 2011 && y <= 2016)
            || (d >= 18 && d <= 24 && w == Monday && m == November && y >= 2017)
            // Immaculate Conception
            || (d == 8 && m == December)
            // Christmas Eve
            || (d == 24 && m == December)
            // Christmas
            || (d == 25 && m == December)
            // New Year's Eve
            || ((d == 31 || (d == 30 && w == Friday)) && m == December))
            return false; // NOLINT(readability-simplify-boolean-expr)
        return true;
    }

}

