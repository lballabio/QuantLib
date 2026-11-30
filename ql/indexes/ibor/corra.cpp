/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2023 Aditya Narayan Das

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

#include <ql/currencies/america.hpp>
#include <ql/indexes/ibor/corra.hpp>
#include <ql/time/calendars/canada.hpp>

namespace QuantLib {
    Corra::Corra(const Handle<YieldTermStructure>& h)
    : OvernightIndex("CORRA", 0, CADCurrency(), Canada(), Actual365Fixed(), h) {}

    ext::shared_ptr<IborIndex> Corra::clone(const Handle<YieldTermStructure>& h) const {
        return ext::make_shared<Corra>(h);
    }
}