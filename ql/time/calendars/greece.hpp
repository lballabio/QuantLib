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

/*! \file greece.hpp
    \brief Greek calendar
*/

#ifndef quantlib_greece_calendar_hpp
#define quantlib_greece_calendar_hpp

#include <ql/time/calendar.hpp>

namespace QuantLib {

    //! Greek calendars
    /*! Public holidays:
        <ul>
        <li>Saturdays</li>
        <li>Sundays</li>
        <li>New Year's Day, January 1st</li>
        <li>Epiphany, January 6th</li>
        <li>Greek Independence Day, March 25th</li>
        <li>Clean Monday (Orthodox)</li>
        <li>Orthodox Good Friday</li>
        <li>Orthodox Easter Monday</li>
        <li>Labour Day, May 1st</li>
        <li>Holy Spirit Day (Monday after Orthodox Pentecost)</li>
        <li>Assumption, August 15th</li>
        <li>Greek National Day, October 28th</li>
        <li>Christmas, December 25th</li>
        <li>Boxing Day, December 26th</li>
        </ul>

        Holidays for the Athens stock exchange
        (data from the exchange's trading calendars):
        all public holidays, plus
        <ul>
        <li>Catholic Good Friday</li>
        <li>Catholic Easter Monday</li>
        <li>Christmas Eve, December 24th</li>
        <li>New Year's Eve, December 31st, 2027</li>
        </ul>

        \ingroup calendars
    */
    class Greece : public Calendar {
      private:
        class PublicImpl : public Calendar::OrthodoxImpl {
          public:
            std::string name() const override { return "Greece"; }
            bool isBusinessDay(const Date&) const override;
        };
        class ASEImpl final : public Calendar::WesternImpl {
          public:
            std::string name() const override { return "Greece"; }
            bool isBusinessDay(const Date&) const override;
        };
      public:
        enum Market { Public,   //!< Public holidays
                      ASE       //!< Athens stock exchange
        };
        explicit Greece(Market market = ASE);
    };

}


#endif
