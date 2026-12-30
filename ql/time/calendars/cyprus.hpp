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

/*! \file cyprus.hpp
    \brief Cyprus calendar
*/

#ifndef quantlib_cyprus_calendar_hpp
#define quantlib_cyprus_calendar_hpp

#include <ql/time/calendar.hpp>

namespace QuantLib {

    //! Cyprus calendars
    /*! Public holidays:
        <ul>
        <li>Saturdays</li>
        <li>Sundays</li>
        <li>New Year's Day, January 1st</li>
        <li>Epiphany, January 6th</li>
        <li>Greek Independence Day, March 25th</li>
        <li>Cyprus National Day, April 1st</li>
        <li>Clean Monday (Orthodox)</li>
        <li>Orthodox Good Friday</li>
        <li>Orthodox Easter Monday</li>
        <li>Orthodox Easter Tuesday</li>
        <li>Labour Day, May 1st</li>
        <li>Holy Spirit Day (Monday after Orthodox Pentecost)</li>
        <li>Assumption, August 15th</li>
        <li>Cyprus Independence Day, October 1st</li>
        <li>Greek National Day, October 28th</li>
        <li>Christmas Eve, December 24th</li>
        <li>Christmas, December 25th</li>
        <li>Boxing Day, December 26th</li>
        </ul>

        Holidays for the Cyprus stock exchange:
        all public holidays, plus
        <ul>
        <li>Catholic Good Friday</li>
        <li>Catholic Easter Monday</li>
        </ul>

        \ingroup calendars
    */
    class Cyprus : public Calendar {
      private:
        class PublicImpl : public Calendar::OrthodoxImpl {
          public:
            std::string name() const override { return "Cyprus"; }
            bool isBusinessDay(const Date&) const override;
        };
        class CSEImpl final : public Calendar::WesternImpl {
          public:
            std::string name() const override { return "Cyprus"; }
            bool isBusinessDay(const Date&) const override;
        };
      public:
        enum Market { Public,   //!< Public holidays
                      CSE       //!< Cyprus stock exchange
        };
        explicit Cyprus(Market market = CSE);
    };

}


#endif
