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

/*! \file colombia.hpp
    \brief Colombian calendar
*/

#ifndef quantlib_colombia_calendar_hpp
#define quantlib_colombia_calendar_hpp

#include <ql/time/calendar.hpp>

namespace QuantLib {

    //! Colombian calendars
    /*! Holidays for the Colombian stock exchange (Bolsa de Valores de Colombia):
        <ul>
        <li>Saturdays</li>
        <li>Sundays</li>
        <li>New Year's Day, January 1st (January 2nd when it falls on a Monday)</li>
        <li>Epiphany, January 6th (moved to the following Monday)</li>
        <li>St. Joseph's Day, March 19th (moved to the following Monday)</li>
        <li>Maundy Thursday</li>
        <li>Good Friday</li>
        <li>Labour Day, May 1st</li>
        <li>Ascension Day (moved to the following Monday)</li>
        <li>Corpus Christi (moved to the following Monday)</li>
        <li>Sacred Heart (moved to the following Monday)</li>
        <li>Saint Peter and Saint Paul, June 29th (moved to the following Monday)</li>
        <li>Our Lady of the Rosary of Chiquinquirá, July 9th (moved to the
            following Monday since 2026, per Law 2578 of 2026)</li>
        <li>Declaration of Independence, July 20th</li>
        <li>Battle of Boyacá, August 7th</li>
        <li>Assumption, August 15th (moved to the following Monday)</li>
        <li>Columbus Day, October 12th (moved to the following Monday)</li>
        <li>All Saints' Day, November 1st (moved to the following Monday)</li>
        <li>Independence of Cartagena, November 11th (moved to the following Monday)</li>
        <li>Immaculate Conception, December 8th</li>
        <li>Christmas, December 25th</li>
        <li>New Year's Eve, December 31st (non-trading day of the exchange since 2024)</li>
        </ul>

        The movable holidays follow Law 51 of 1983 (Ley Emiliani).

        \ingroup calendars
    */
    class Colombia : public Calendar {
      private:
        class CseImpl final : public Calendar::WesternImpl {
          public:
            std::string name() const override { return "Colombian stock exchange"; }
            bool isBusinessDay(const Date&) const override;
        };
      public:
        enum Market {
            CSE    //!< Colombian stock exchange
        };
        explicit Colombia(Market market = CSE);
    };

}


#endif
