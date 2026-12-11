/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 cibstival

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

/*! \file krwcd.hpp
    \brief %KRW %CD 91-day rate
*/

#ifndef quantlib_krw_cd_hpp
#define quantlib_krw_cd_hpp

#include <ql/currencies/asia.hpp>
#include <ql/indexes/iborindex.hpp>
#include <ql/time/calendars/southkorea.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>

namespace QuantLib {

    //! %KRW %CD 91-day rate
    /*! Rate on 91-day certificates of deposit issued by AAA-rated
        Korean banks, administered and published by the Korea
        Financial Investment Association (KOFIA).  It is the
        reference floating rate of standard KRW interest-rate swaps
        (ISDA floating rate option "KRW-CD 91D").

        Conventions follow the KRW IRS market: fixing one Seoul
        business day before the start of the accrual period,
        Actual/365 (Fixed), Modified Following.

        The tenor is expressed as 13 weeks, i.e., 91 calendar days
        (a tenor in days would be advanced in business days).

        \note KRW swaps pay quarterly on both legs; when building
              a swap on this index, the floating-leg tenor should be
              set explicitly to three months.

        See <https://www.kofiabond.or.kr/index_en.html>.

        \note The Financial Services Commission plans to remove the
              CD rate from the list of critical benchmarks at the end
              of 2030, in favor of KOFR.
    */
    class KrwCd91D : public IborIndex {
      public:
        explicit KrwCd91D(const Handle<YieldTermStructure>& h = {})
        : IborIndex("KRW-CD", Period(13, Weeks), 1, KRWCurrency(),
                    SouthKorea(SouthKorea::Settlement), ModifiedFollowing,
                    false, Actual365Fixed(), h) {}
    };

}

#endif
