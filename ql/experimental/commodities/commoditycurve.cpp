/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2008 J. Erik Radmall
 Copyright (C) 2026 losterbr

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

#include <ql/experimental/commodities/commoditycurve.hpp>
#include <ql/experimental/commodities/commoditypricinghelpers.hpp>
#include <set>
#include <utility>

namespace QuantLib {

    namespace {
        void checkBasisChain(const CommodityCurve* target,
                             const ext::shared_ptr<CommodityCurve>& basis) {
            std::set<const CommodityCurve*> visited;
            for (const CommodityCurve* curve = basis.get(); curve;
                 curve = curve->basisOfCurve().get()) {
                QL_REQUIRE(curve != target && visited.insert(curve).second,
                           "cyclic basis curve chain");
            }
        }
    }

    CommodityCurve::CommodityCurve(std::string name,
                                   CommodityType commodityType,
                                   Currency currency,
                                   UnitOfMeasure unitOfMeasure,
                                   const Calendar& calendar,
                                   const std::vector<Date>& dates,
                                   std::vector<Real> prices,
                                   const DayCounter& dayCounter)
    : TermStructure(dates.at(0), calendar, dayCounter),
      InterpolatedCurve<ForwardFlat>(std::vector<Time>(), std::move(prices)),
      name_(std::move(name)),
      commodityType_(std::move(commodityType)), unitOfMeasure_(std::move(unitOfMeasure)),
      currency_(std::move(currency)), dates_(dates), basisOfCurveUomConversionFactor_(1) {

        QL_REQUIRE(dates_.size()>1, "too few dates");
        QL_REQUIRE(data_.size()==dates_.size(), "dates/prices count mismatch");

        setupTimes(dates_, dates_[0], dayCounter);
        setupInterpolation();
    }

    CommodityCurve::CommodityCurve(std::string name,
                                   CommodityType commodityType,
                                   Currency currency,
                                   UnitOfMeasure unitOfMeasure,
                                   const Calendar& calendar,
                                   const DayCounter& dayCounter)
    : TermStructure(0, calendar, dayCounter), name_(std::move(name)),
      commodityType_(std::move(commodityType)), unitOfMeasure_(std::move(unitOfMeasure)),
      currency_(std::move(currency)), basisOfCurveUomConversionFactor_(1) {}

    CommodityCurve& CommodityCurve::operator=(const CommodityCurve& other) {
        if (this != &other) {
            checkBasisChain(this, other.basisOfCurve_);
            TermStructure::operator=(other);
            InterpolatedCurve<ForwardFlat>::operator=(other);
            name_ = other.name_;
            commodityType_ = other.commodityType_;
            unitOfMeasure_ = other.unitOfMeasure_;
            currency_ = other.currency_;
            dates_ = other.dates_;
            basisOfCurve_ = other.basisOfCurve_;
            basisOfCurveUomConversionFactor_ = other.basisOfCurveUomConversionFactor_;
            basisOfCurveUnitOfMeasure_ = other.basisOfCurveUnitOfMeasure_;
            notifyObservers();
        }
        return *this;
    }

    void CommodityCurve::setPrices(std::map<Date, Real>& prices) {
        QL_REQUIRE(prices.size()>1, "too few prices");

        dates_.clear();
        data_.clear();
        for (auto & price : prices) {
            dates_.push_back(price.first);
            data_.push_back(price.second);
        }

        setupTimes(dates_, dates_[0], dayCounter());
        setupInterpolation();
        notifyObservers();
    }

    void CommodityCurve::setBasisOfCurve(
                      const ext::shared_ptr<CommodityCurve>& basisOfCurve) {
        QL_REQUIRE(basisOfCurve, "null basis curve");
        checkBasisChain(this, basisOfCurve);
        Real conversionFactor = CommodityPricingHelper::calculateUomPriceConversionFactor(
            commodityType_, basisOfCurve->unitOfMeasure_, unitOfMeasure_);
        if (basisOfCurve_ != basisOfCurve) {
            unregisterWith(basisOfCurve_);
            registerWith(basisOfCurve);
        }
        basisOfCurve_ = basisOfCurve;
        basisOfCurveUomConversionFactor_ = conversionFactor;
        basisOfCurveUnitOfMeasure_ = basisOfCurve->unitOfMeasure();
        notifyObservers();
    }

    Real CommodityCurve::basisOfCurvePriceConversionFactor() const {
        QL_REQUIRE(!basisOfCurve_->unitOfMeasure().empty(), "basis curve has no unit of measure");
        if (basisOfCurve_->unitOfMeasure() == basisOfCurveUnitOfMeasure_)
            return basisOfCurveUomConversionFactor_;
        return CommodityPricingHelper::calculateUomPriceConversionFactor(
            commodityType_, basisOfCurve_->unitOfMeasure(), unitOfMeasure_);
    }

    std::ostream& operator<<(std::ostream& out, const CommodityCurve& curve) {
        out << "[" << curve.name_ << "] (" << curve.currency_.code()
            << "/" << curve.unitOfMeasure_.code() << ")";
        if (curve.basisOfCurve_ != nullptr)
            out << "; basis to (" << (*curve.basisOfCurve_) << ")";
        return out;
    }

}
