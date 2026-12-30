/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 P Vardhan Reddy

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

/*! \file tensionsplineinterpolation.hpp
    \brief C2 exponential tension spline interpolation between discrete points
*/

#ifndef quantlib_tension_spline_interpolation_hpp
#define quantlib_tension_spline_interpolation_hpp

#include <ql/errors.hpp>
#include <ql/math/interpolation.hpp>
#include <ql/math/interpolations/cubicinterpolation.hpp>
#include <ql/methods/finitedifferences/tridiagonaloperator.hpp>
#include <cmath>
#include <vector>

namespace QuantLib {

    namespace detail {

        template <class I1, class I2>
        class TensionSplineInterpolationImpl;

    }

    //! %C2 exponential tension spline interpolation between discrete points
    /*! Reference: Andersen & Piterbarg, "Interest Rate Modeling", Vol. 1,
        Section 6.A.3; Schweikert (1966); Pruess (1976).

        For a tension parameter \f$ \sigma \ge 0 \f$, the interpolant converges
        to a \f$ C^2 \f$ cubic spline as \f$ \sigma \to 0^+ \f$ and to
        piecewise linear interpolation as \f$ \sigma \to \infty \f$.

        \ingroup interpolations
        \warning See the Interpolation class for information about the
                 required lifetime of the underlying data.
    */
    class TensionSplineInterpolation : public Interpolation {
      public:
        /*! \pre the \f$ x \f$ values must be sorted. */
        template <class I1, class I2>
        TensionSplineInterpolation(
            const I1& xBegin,
            const I1& xEnd,
            const I2& yBegin,
            Real tension = 1.0,
            CubicInterpolation::BoundaryCondition leftCondition =
                CubicInterpolation::SecondDerivative,
            Real leftConditionValue = 0.0,
            CubicInterpolation::BoundaryCondition rightCondition =
                CubicInterpolation::SecondDerivative,
            Real rightConditionValue = 0.0) {
            impl_ = ext::shared_ptr<Interpolation::Impl>(
                new detail::TensionSplineInterpolationImpl<I1, I2>(
                    xBegin,
                    xEnd,
                    yBegin,
                    tension,
                    leftCondition,
                    leftConditionValue,
                    rightCondition,
                    rightConditionValue));
            impl_->update();
        }
    };

    //! %C2 exponential tension spline factory and traits
    /*! \ingroup interpolations */
    class TensionSpline {
      public:
        explicit TensionSpline(
            Real tension = 1.0,
            CubicInterpolation::BoundaryCondition leftCondition =
                CubicInterpolation::SecondDerivative,
            Real leftConditionValue = 0.0,
            CubicInterpolation::BoundaryCondition rightCondition =
                CubicInterpolation::SecondDerivative,
            Real rightConditionValue = 0.0)
        : tension_(tension), leftType_(leftCondition),
          leftValue_(leftConditionValue), rightType_(rightCondition),
          rightValue_(rightConditionValue) {}

        template <class I1, class I2>
        Interpolation interpolate(const I1& xBegin,
                                  const I1& xEnd,
                                  const I2& yBegin) const {
            return TensionSplineInterpolation(
                xBegin, xEnd, yBegin, tension_,
                leftType_, leftValue_, rightType_, rightValue_);
        }

        static const bool global = true;
        static const Size requiredPoints = 2;

      private:
        Real tension_;
        CubicInterpolation::BoundaryCondition leftType_;
        Real leftValue_;
        CubicInterpolation::BoundaryCondition rightType_;
        Real rightValue_;
    };

    namespace detail {

        template <class I1, class I2>
        class TensionSplineInterpolationImpl final
            : public Interpolation::templateImpl<I1, I2> {
          public:
            TensionSplineInterpolationImpl(
                const I1& xBegin,
                const I1& xEnd,
                const I2& yBegin,
                Real tension,
                CubicInterpolation::BoundaryCondition leftCondition,
                Real leftConditionValue,
                CubicInterpolation::BoundaryCondition rightCondition,
                Real rightConditionValue)
            : Interpolation::templateImpl<I1, I2>(
                  xBegin, xEnd, yBegin, TensionSpline::requiredPoints),
              n_(std::distance(xBegin, xEnd)),
              tension_(tension),
              leftType_(leftCondition),
              leftValue_(leftConditionValue),
              rightType_(rightCondition),
              rightValue_(rightConditionValue),
              h_(n_ - 1),
              S_(n_ - 1),
              d_(n_ - 1),
              e_(n_ - 1),
              M_(n_),
              primitiveConst_(n_),
              L_(n_),
              rhs_(n_) {
                QL_REQUIRE(tension_ >= 0.0,
                           "tension (" << tension_ << ") must be non-negative");
                QL_REQUIRE(leftType_ == CubicInterpolation::SecondDerivative ||
                               leftType_ == CubicInterpolation::FirstDerivative,
                           "unsupported left boundary condition");
                QL_REQUIRE(rightType_ == CubicInterpolation::SecondDerivative ||
                               rightType_ == CubicInterpolation::FirstDerivative,
                           "unsupported right boundary condition");
            }

            void update() override {
                for (Size i = 0; i < n_ - 1; ++i) {
                    h_[i] = this->xBegin_[i + 1] - this->xBegin_[i];
                    S_[i] = (this->yBegin_[i + 1] - this->yBegin_[i]) / h_[i];
                    const Real z = tension_ * h_[i];
                    d_[i] = h_[i] * phi(z);
                    e_[i] = h_[i] * psi(z);
                }

                // Left boundary condition
                if (leftType_ == CubicInterpolation::SecondDerivative) {
                    L_.setFirstRow(1.0, 0.0);
                    rhs_[0] = leftValue_;
                } else {
                    L_.setFirstRow(d_[0], e_[0]);
                    rhs_[0] = S_[0] - leftValue_;
                }

                // Interior C1 continuity rows
                for (Size i = 1; i < n_ - 1; ++i) {
                    L_.setMidRow(i, e_[i - 1], d_[i - 1] + d_[i], e_[i]);
                    rhs_[i] = S_[i] - S_[i - 1];
                }

                // Right boundary condition
                if (rightType_ == CubicInterpolation::SecondDerivative) {
                    L_.setLastRow(0.0, 1.0);
                    rhs_[n_ - 1] = rightValue_;
                } else {
                    L_.setLastRow(e_[n_ - 2], d_[n_ - 2]);
                    rhs_[n_ - 1] = rightValue_ - S_[n_ - 2];
                }

                M_ = L_.solveFor(rhs_);

                // Precompute endpoint slopes for C1 linear extrapolation
                leftSlope_ = S_[0] - d_[0] * M_[0] - e_[0] * M_[1];
                rightSlope_ = S_[n_ - 2] + e_[n_ - 2] * M_[n_ - 2] +
                              d_[n_ - 2] * M_[n_ - 1];

                // Precompute cumulative primitive at each knot
                primitiveConst_[0] = 0.0;
                for (Size i = 0; i < n_ - 1; ++i) {
                    const Real hi = h_[i];
                    const Real z = tension_ * hi;
                    const Real linearArea =
                        0.5 * hi * (this->yBegin_[i] + this->yBegin_[i + 1]);
                    const Real splineArea =
                        (M_[i] + M_[i + 1]) * hi * hi * hi * basisIntegral(1.0, z);
                    primitiveConst_[i + 1] =
                        primitiveConst_[i] + linearArea + splineArea;
                }
            }

            Real value(Real x) const override {
                if (x < this->xBegin_[0])
                    return this->yBegin_[0] + leftSlope_ * (x - this->xBegin_[0]);
                if (x > this->xBegin_[n_ - 1])
                    return this->yBegin_[n_ - 1] +
                           rightSlope_ * (x - this->xBegin_[n_ - 1]);

                const Size i = this->locate(x);
                const Real hi = h_[i];
                const Real tau = (x - this->xBegin_[i]) / hi;
                const Real omega = 1.0 - tau;
                const Real z = tension_ * hi;
                const Real hi2 = hi * hi;

                return this->yBegin_[i] * omega + this->yBegin_[i + 1] * tau +
                       M_[i] * hi2 * basisValue(omega, z) +
                       M_[i + 1] * hi2 * basisValue(tau, z);
            }

            Real primitive(Real x) const override {
                if (x < this->xBegin_[0]) {
                    const Real dx = x - this->xBegin_[0];
                    return dx * (this->yBegin_[0] + 0.5 * leftSlope_ * dx);
                }
                if (x > this->xBegin_[n_ - 1]) {
                    const Real dx = x - this->xBegin_[n_ - 1];
                    return primitiveConst_[n_ - 1] +
                           dx * (this->yBegin_[n_ - 1] + 0.5 * rightSlope_ * dx);
                }

                const Size i = this->locate(x);
                const Real hi = h_[i];
                const Real dx = x - this->xBegin_[i];
                const Real tau = dx / hi;
                const Real omega = 1.0 - tau;
                const Real z = tension_ * hi;
                const Real hi3 = hi * hi * hi;

                return primitiveConst_[i] +
                       dx * (this->yBegin_[i] + 0.5 * S_[i] * dx) +
                       M_[i] * hi3 *
                           (basisIntegral(1.0, z) - basisIntegral(omega, z)) +
                       M_[i + 1] * hi3 * basisIntegral(tau, z);
            }

            Real derivative(Real x) const override {
                if (x < this->xBegin_[0])
                    return leftSlope_;
                if (x > this->xBegin_[n_ - 1])
                    return rightSlope_;

                const Size i = this->locate(x);
                const Real hi = h_[i];
                const Real tau = (x - this->xBegin_[i]) / hi;
                const Real omega = 1.0 - tau;
                const Real z = tension_ * hi;

                return S_[i] - M_[i] * hi * basisDerivative(omega, z) +
                       M_[i + 1] * hi * basisDerivative(tau, z);
            }

            Real secondDerivative(Real x) const override {
                if (x < this->xBegin_[0] || x > this->xBegin_[n_ - 1])
                    return 0.0;

                const Size i = this->locate(x);
                const Real hi = h_[i];
                const Real tau = (x - this->xBegin_[i]) / hi;
                const Real omega = 1.0 - tau;
                const Real z = tension_ * hi;

                return M_[i] * basisSecondDerivative(omega, z) +
                       M_[i + 1] * basisSecondDerivative(tau, z);
            }

          private:
            static constexpr Real smallZ_ = 0.05;

            // (z * coth(z) - 1) / z^2
            static Real phi(Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    return 1.0 / 3.0 +
                           z2 * (-1.0 / 45.0 +
                                 z2 * (2.0 / 945.0 - z2 / 4725.0));
                }
                const Real e2 = std::exp(-2.0 * z);
                const Real denom = -std::expm1(-2.0 * z);
                const Real cothZ = (1.0 + e2) / denom;
                return (z * cothZ - 1.0) / (z * z);
            }

            // (1 - z / sinh(z)) / z^2
            static Real psi(Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    return 1.0 / 6.0 +
                           z2 * (-7.0 / 360.0 +
                                 z2 * (31.0 / 15120.0 - 127.0 * z2 / 604800.0));
                }
                const Real denom = -std::expm1(-2.0 * z);
                const Real invSinhZ = 2.0 * std::exp(-z) / denom;
                return (1.0 - z * invSinhZ) / (z * z);
            }

            // (sinh(z * xi) / sinh(z) - xi) / z^2
            static Real basisValue(Real xi, Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    const Real xi2 = xi * xi;
                    const Real c0 = xi * (xi2 - 1.0) / 6.0;
                    const Real c1 =
                        xi * (xi2 - 1.0) * (3.0 * xi2 - 7.0) / 360.0;
                    const Real c2 =
                        xi * (xi2 - 1.0) *
                        (3.0 * xi2 * xi2 - 18.0 * xi2 + 31.0) / 15120.0;
                    return c0 + z2 * (c1 + z2 * c2);
                }
                const Real sinhRatio = basisSecondDerivative(xi, z);
                return (sinhRatio - xi) / (z * z);
            }

            // (z * cosh(z * xi) / sinh(z) - 1) / z^2
            static Real basisDerivative(Real xi, Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    const Real xi2 = xi * xi;
                    const Real c0 = (3.0 * xi2 - 1.0) / 6.0;
                    const Real c1 = (15.0 * xi2 * xi2 - 30.0 * xi2 + 7.0) / 360.0;
                    const Real c2 =
                        (21.0 * xi2 * xi2 * xi2 - 105.0 * xi2 * xi2 +
                         147.0 * xi2 - 31.0) /
                        15120.0;
                    return c0 + z2 * (c1 + z2 * c2);
                }
                const Real denom = -std::expm1(-2.0 * z);
                const Real coshRatio =
                    (std::exp(-z * (1.0 - xi)) + std::exp(-z * (1.0 + xi))) /
                    denom;
                return (z * coshRatio - 1.0) / (z * z);
            }

            // sinh(z * xi) / sinh(z)
            static Real basisSecondDerivative(Real xi, Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    const Real xi2 = xi * xi;
                    return xi * (1.0 + z2 * (xi2 - 1.0) *
                                           (1.0 / 6.0 +
                                            z2 * (3.0 * xi2 - 7.0) / 360.0));
                }
                const Real denom = -std::expm1(-2.0 * z);
                return std::exp(-z * (1.0 - xi)) *
                       (-std::expm1(-2.0 * z * xi)) / denom;
            }

            // integral_0^xi basisValue(s, z) ds
            //   = ((cosh(z * xi) - 1) / (z * sinh(z)) - xi^2 / 2) / z^2
            static Real basisIntegral(Real xi, Real z) {
                if (z < smallZ_) {
                    const Real z2 = z * z;
                    const Real xi2 = xi * xi;
                    const Real c0 = xi2 * (xi2 - 2.0) / 24.0;
                    const Real c1 =
                        xi2 * (xi2 * xi2 - 5.0 * xi2 + 7.0) / 720.0;
                    const Real c2 =
                        xi2 * (3.0 * xi2 * xi2 * xi2 - 28.0 * xi2 * xi2 +
                               98.0 * xi2 - 124.0) /
                        120960.0;
                    return c0 + z2 * (c1 + z2 * c2);
                }
                const Real denom = -std::expm1(-2.0 * z);
                const Real em = std::expm1(-z * xi);
                const Real coshM1OverSinh =
                    std::exp(-z * (1.0 - xi)) * (em * em) / denom;
                return (coshM1OverSinh / z - 0.5 * xi * xi) / (z * z);
            }

            Size n_;
            Real tension_;
            CubicInterpolation::BoundaryCondition leftType_;
            Real leftValue_;
            CubicInterpolation::BoundaryCondition rightType_;
            Real rightValue_;
            Real leftSlope_ = 0.0;
            Real rightSlope_ = 0.0;
            std::vector<Real> h_, S_, d_, e_;
            Array M_;
            std::vector<Real> primitiveConst_;
            TridiagonalOperator L_;
            Array rhs_;
        };

    }

}

#endif