/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2011 Klaus Spanderen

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

/*! \file fdmaffinemodeltermstructure.cpp
*/

#include <ql/methods/finitedifferences/utilities/fdmaffinemodeltermstructure.hpp>
#include <ql/models/model.hpp>
#include <cmath>
#include <utility>

namespace QuantLib {

    FdmAffineModelTermStructure::FdmAffineModelTermStructure(Array r,
                                                             const Calendar& cal,
                                                             const DayCounter& dayCounter,
                                                             const Date& referenceDate,
                                                             const Date& modelReferenceDate,
                                                             ext::shared_ptr<AffineModel> model)
    : YieldTermStructure(referenceDate, cal, dayCounter), r_(std::move(r)),
      t_(dayCounter.yearFraction(modelReferenceDate, referenceDate)), model_(std::move(model)) {
        registerWith(model_);
    }

    Date FdmAffineModelTermStructure::maxDate() const {
        return Date::maxDate();
    }

    void FdmAffineModelTermStructure::setVariable(const Array& r) {
        if (r.size() != r_.size())
            coefficients_.clear();
        r_ = r;
        notifyObservers();
    }

    void FdmAffineModelTermStructure::update() {
        coefficients_.clear();
        YieldTermStructure::update();
    }

    DiscountFactor FdmAffineModelTermStructure::discountImpl(Time T) const {
        auto stored = coefficients_.find(T);
        if (stored == coefficients_.end()) {
            Array r(r_.size(), 0.0);
            std::vector<Real> c = {model_->discountBond(t_, T+t_, r)};
            bool usable = std::isnormal(c[0]);
            for (Size i=0; usable && i < r.size(); ++i) {
                r[i] = 1.0;
                const Real price = model_->discountBond(t_, T+t_, r);
                r[i] = 0.0;
                // the price can be normal although exp(-Bi) isn't: then the ratio overflows
                usable = std::isnormal(price) && std::isnormal(Real(c[0] / price));
                if (usable)
                    c.push_back(std::log(c[0] / price));
            }
            if (!usable)
                c.clear();
            stored = coefficients_.emplace(T, std::move(c)).first;
        }

        const std::vector<Real>& c = stored->second;
        if (c.empty())
            return model_->discountBond(t_, T+t_, r_);

        Real exponent = 0.0;
        for (Size i=0; i < r_.size(); ++i)
            exponent -= c[i+1] * r_[i];
        return c[0] * std::exp(exponent);
    }
}
